#include "Editor/App/Editor.h"

#include "Engine/Systems/Project/DataAssets.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/SimulationClock.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/SwimEngine.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <iostream>

namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::Value;
	using Swim::Platform::KeyCode;
	using Swim::Platform::MouseButton;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		std::string Lower(std::string text)
		{
			std::transform(text.begin(), text.end(), text.begin(),
				[](unsigned char c)
				{
					return static_cast<char>(std::tolower(c));
				});
			return text;
		}

	} // namespace

	Engine::SceneDocument MakeNewScene(const Engine::TypeRegistry& types, const std::string& name)
	{
		Engine::SceneDocument document;
		document.Name = name;

		for (const auto& type : types.GetTypes())
		{
			if (type->Kind == Engine::TypeCategory::SceneSetting && type->Module.empty()) // A game's own ones follow its code.
			{
				document.Settings.Components.push_back(MakeComponent(*type));
			}
		}

		EntityRecord sun = MakeEntity("Sun", { { 0.0f, 6.0f, 0.0f }, { -48.0f, 35.0f, 0.0f }, glm::vec3(1.0f) });
		sun.Id = document.NewId();
		sun.Components.push_back(MakeComponent(*types.Find("Light")));
		SetField(sun.Components.back().Fields, "Kind", Value::MakeEnum("Directional"));
		SetField(sun.Components.back().Fields, "Intensity", Value::MakeFloat(4.0));
		document.Insert(std::move(sun));

		EntityRecord camera = MakeEntity("Camera", { { 0.0f, 3.0f, 9.0f }, { -14.0f, 0.0f, 0.0f }, glm::vec3(1.0f) });
		camera.Id = document.NewId();
		camera.Components.push_back(MakeComponent(*types.Find("Camera")));
		document.Insert(std::move(camera));
		return document;
	}

	Editor::Editor(Engine::SwimEngine& engine, EditorOptions options) : engine(engine), options(std::move(options)), content(types)
	{
		Engine::RegisterEngineTypes(types);
		types.PublishBehaviors(engine.GetSceneSystem()->GetBehaviorRegistry());
		ListenToSession();
		engine.SetCameraComponentsEnabled(false);
		engine.SetCloseRequest(
			[this]
			{
				return RequestClose();
			});
		engine.SetConsoleOverlayEnabled(false);
		engine.SetGameEnd(
			[this]
			{
				plugins.ProjectClosing(); // They may use anything of the engine when they go.
				gameCode.Withdraw();
			});
		engine.GetSceneSystem()->SetFailureHandler(
			[this](const std::string& what)
			{
				if (!playing)
				{
					return false;
				}

				// Not here: this is inside the scene's update.
				Defer(
					[this, what]
					{
						if (playing)
						{
							spdlog::error("[Game] Play was stopped: the game threw \"{}\".", what);
							Stop();
						}
					});
				return true;
			});
		engine.SetBeforeGameplay(
			[this](double realDelta)
			{
				Frame(realDelta);
			});
	}

	Editor::~Editor()
	{
		agentTransport.Stop();
		engine.GetSceneSystem()->SetFailureHandler({});
		engine.SetGameEnd({});

		if (engine.GetJobSystem() && autosaveJob)
		{
			engine.GetJobSystem()->Wait(autosaveJob);
		}
	}

	// --- The frame --------------------------------------------------------------------

	void Editor::FirstFrame()
	{
		started = true;
		settingsFile = engine.GetPlatformSystem().GetFileSystem().GetUserDataRoot() / "editor.json";
		settings.Load(settingsFile);

		// The game hears only what the game view passes on.
		auto services = engine.GetSceneSystem()->GetServices();
		services.Input = &gameInput;
		services.SetMouseCapture = [this](bool captured)
		{
			gameWantsMouse = captured;
			SetPlayInput(gameHasInput);
		};
		engine.GetSceneSystem()->SetServices(std::move(services));
		engine.SetGameInput(&gameInput,
			[this]
			{
				FeedGameInput();
			});
		engine.SetAfterGameplay(
			[this]
			{
				LookFreely();
			});
		RegisterViewKeys();

		// A game that quits ends its run, not the editor.
		engine.GetCommandRegistry()->Register("quit",
			[this](const std::vector<std::string>&)
			{
				if (playing)
				{
					Defer(
						[this]
						{
							Stop();
						});
				}
				else
				{
					engine.Quit();
				}
			});

		if (!options.Script.empty())
		{
			RunScriptFile(options.Script);
		}

		if (settings.AgentAccess || !options.AgentConnection.empty())
		{
			StartAgentAccess();
		}

		if (!options.Project.empty())
		{
			OpenProject(options.Project);
		}
		else if (settings.ReopenLast && !settings.Recent.empty())
		{
			OpenProject(PathFromUtf8(settings.Recent.front().File));
		}
	}

	bool Editor::Prepare()
	{
		Engine::UiRuntime* ui = engine.GetUiRuntime();
		const auto& render = engine.GetRenderServices();

		if (!ui || !engine.GetInputSystem() || !render.HasRenderer())
		{
			return false;
		}

		const Swim::Platform::Window* window = engine.GetWindow();
		const float display = window ? window->GetDpiScale() : 1.0f;
		const float scale = settings.InterfaceScale > 0.0 ? static_cast<float>(settings.InterfaceScale) : std::clamp(display, 0.75f, 4.0f);

		if (rendererSerial != ui->GetSerial())
		{
			rendererSerial = ui->GetSerial();
			icons = {};
			gridEntity = entt::null;
			gridReady = false;
			gui.SetFonts({ ui->GetFonts(), ui->GetBoldFonts(), ui->GetMonoFonts() });
		}

		if (icons.Rgba.empty() || icons.Scale != scale)
		{
			icons = DrawIcons(scale);
			iconTexture = render.Meshes->RegisterTexture("Editor/Icons", static_cast<std::uint32_t>(icons.Width), static_cast<std::uint32_t>(icons.Height),
				icons.Rgba, false, false);
			render.Meshes->MakeUrgent(iconTexture);
		}

		gui.SetIcons(render.Meshes->IsResident(iconTexture) ? &icons : nullptr, render.Meshes->GetBindlessIndex(iconTexture),
			render.Materials->GetSamplerIndex(false));
		interfaceScale = scale;
		return true;
	}

	void Editor::Frame(double realDelta)
	{
		if (!started)
		{
			FirstFrame();
		}

		seconds += realDelta;
		worstDelta = std::max(worstDelta, realDelta);
		FinishOpening(false);
		engineDelta = realDelta;
		UpdateBuild();
		plugins.Update(realDelta);
		UpdateExport();
		log.Update();

		if (!Prepare())
		{
			return;
		}

		if (moduleWaits && !playing && scene && TakeNewModule())
		{
			Say("The new " + project->Module + " is in use.");
		}

		if (startPlaying && ((spawner && spawner->IsRunning()) || IsGameSceneActive()))
		{
			startPlaying = false;
			engine.GetStateMachine().Play();
		}
		else if (playing && !startPlaying && engine.GetStateMachine().IsStopped())
		{
			Stop(); // The game, or a console command, ended it.
		}
		else if (!playing && !engine.GetStateMachine().IsStopped())
		{
			engine.GetStateMachine().Stop(); // Only a copy of the scene is played, never the edited one.
		}

		SetUiOptions();

		content.GetData().Update();

		if (scene && !contentStale)
		{
			content.Update(*scene);

			for (std::size_t i = 0; i < builders.size(); ++i)
			{
				builders[i]->Update(GetPlayedDocument(), session.GetRevision(), engine.IsFrozen() ? 0.0 : realDelta);
			}

			MoveThings(realDelta);
		}

		animation.Update(realDelta);

		if (std::vector<std::string> problems = CollectProblems(); problems != sceneProblems)
		{
			for (const std::string& problem : problems)
			{
				if (std::find(sceneProblems.begin(), sceneProblems.end(), problem) == sceneProblems.end())
				{
					spdlog::warn("[Scene] {}", problem);
				}
			}

			sceneProblems = std::move(problems);
		}

		auto& input = *engine.GetInputSystem();
		RunScript();
		const Point size{ static_cast<float>(engine.GetSurfaceWidth()) / interfaceScale, static_cast<float>(engine.GetSurfaceHeight()) / interfaceScale };
		const bool locked = IsMouseCaptured();
		Gui::Taken taken;
		taken.Keys = (gameHasInput || navigation == 1) && dialog == Dialog::None && !gui.WantsText();

		if ((locked || navigation == 1) && dialog == Dialog::None)
		{
			taken.Pointer = Point{ sceneArea.X + sceneArea.W * 0.5f, sceneArea.Y + sceneArea.H * 0.5f };
		}

		gui.Begin(input, engine.GetUiRuntime()->GetAtlas(), size, interfaceScale, seconds, taken);
		sceneVisible = false;
		sceneHovered = false;
		sceneArea = {};

		if (project && modes.IsFull())
		{
			WatchAssets();
			gui.PushId("Scene");
			ScenePanel({ 0, 0, size.X, size.Y });
			gui.PopId();
		}
		else if (project)
		{
			WatchAssets();
			Rect area{ 0, 0, size.X, size.Y };
			MenuBar(area.CutTop(25));
			Toolbar(area.CutTop(36));
			StatusBar(area.CutBottom(22));
			Docks(area);

			// Work somewhere else in the editor: the keyboard goes there.
			if (gameHasInput && !locked && gui.WasPressed() && !gui.IsHovered(sceneArea))
			{
				SetPlayInput(false);
			}
		}
		else
		{
			Launcher();
		}

		if (recovered && dialog == Dialog::None && project && !opening)
		{
			ShowDialog(Dialog::Recover);
		}

		Dialogs();
		DrawNotice(realDelta);
		FollowFocus();

		for (const auto& file : input.GetFileDrops())
		{
			if (project)
			{
				Defer(
					[this, path = file.Path]
					{
						ImportFile(path, assetFolder);
					});
			}
		}

		Shortcuts();
		engine.GetUiRuntime()->SetPaintLayer(gui.End(), interfaceScale, gui.WantsText());
		input.SetCursorShape(gameHasInput && sceneHovered ? gameInput.GetCursorShape() : gui.GetCursor());

		// What was asked for while drawing happens now, when nothing refers to what it changes. A
		// text field that lost the keyboard to a click has stored its text by then.
		for (auto& action : std::exchange(deferred, {}))
		{
			action();
		}

		if (nextSelection)
		{
			selection = std::move(nextSelection->first);
			selectedAsset = std::move(nextSelection->second);
			nextSelection.reset();
			renaming = 0;
		}

		if (const std::uint64_t id = std::exchange(renameNext, 0); id != 0 && session.GetDocument().Find(id))
		{
			renaming = id;
			renameText = session.GetDocument().Find(id)->Name;
			renameFresh = true;
			renameSeen = false;
		}

		PruneSelection();

		if (project)
		{
			UpdateCamera(realDelta);
			DrawSceneOverlay();
			Autosave();
			UpdatePreview();
		}

		const std::string title =
			project ? (session.IsDirty() ? "* " : "") + GetSceneTitle() + " - " + project->Name + " - Swim Editor" : std::string("Swim Editor");

		if (title != windowTitle)
		{
			windowTitle = title;
			engine.SetWindowTitle(title);
		}

		thumbnails.Update();
		PumpAgents();
		PruneSelection(); // An agent may have deleted what was selected.

		if (freeCamera && gameCamera)
		{
			engine.GetCameraSystem()->GetCamera() = *gameCamera; // The game's code finds what it left.
		}

		if (quitting)
		{
			animation.Closed(); // Its panel is not there at the next start.
			SaveSettings();
			engine.Quit();
		}
	}

	std::vector<std::string> Editor::CollectProblems() const
	{
		std::vector<std::string> all;

		for (const auto& builder : builders)
		{
			for (std::string& problem : builder->GetProblems())
			{
				all.push_back(std::move(problem));
			}
		}

		return all;
	}

	void Editor::PruneSelection()
	{
		std::erase_if(selection,
			[this](std::uint64_t id)
			{
				return id == 0 || !session.GetDocument().Find(id);
			});
	}

	void Editor::ChooseTool(Tool wanted)
	{
		tool = wanted;
		plugins.ChooseTool({});
	}

	void Editor::Shortcuts()
	{
		if (!project || dialog != Dialog::None || opening)
		{
			return;
		}

		const auto& input = *engine.GetInputSystem();

		// Whoever has the keyboard.
		if (UseViewKeys())
		{
			return;
		}

		if (gameHasInput || navigation == 1)
		{
			// The game or the flight has it, but for these.
			if (input.IsKeyTriggered(KeyCode::P) && input.IsControlDown() && navigation == 0)
			{
				Defer([this, hold = input.IsShiftDown()] { hold ? Pause() : Stop(); });
			}
			else if (input.IsKeyTriggered(KeyCode::F10))
			{
				Defer([this] { Step(); });
			}

			return;
		}

		const auto on = [this](KeyCode key, bool withControl, bool withShift, auto action)
		{
			if (gui.Shortcut(key, withControl, withShift))
			{
				Defer(action);
			}
		};
		on(KeyCode::S, true, false, [this] { Save(); });
		on(KeyCode::S, true, true, [this] { ShowDialog(Dialog::SaveAs); });
		on(KeyCode::N, true, false, [this] { WhenSaved([this] { OpenScene(""); }); });
		on(KeyCode::O, true, false, [this] { ShowDialog(Dialog::OpenScene); });
		on(KeyCode::P, true, false, [this] { playing ? Stop() : Play(); });
		on(KeyCode::P, true, true, [this] { Pause(); });
		on(KeyCode::F10, false, false, [this] { Step(); });
		on(KeyCode::B, true, false, [this] { Build(); });
		on(KeyCode::F1, false, false, [this] { ShowDialog(Dialog::Shortcuts); });

		if (navigation == 0 && !gizmo.IsDragging())
		{
			on(KeyCode::Q, false, false, [this] { ChooseTool(Tool::Select); });
			on(KeyCode::W, false, false, [this] { ChooseTool(Tool::Move); });
			on(KeyCode::E, false, false, [this] { ChooseTool(Tool::Rotate); });
			on(KeyCode::R, false, false, [this] { ChooseTool(Tool::Scale); });
			on(KeyCode::X, false, false, [this] { worldAxes = !worldAxes; });
			on(KeyCode::G, false, false, [this] { settings.ShowGrid = !settings.ShowGrid; });
			on(KeyCode::F, false, false, [this] { FrameSelection(); });
		}

		if (playing)
		{
			return; // The scene file is not touched while a game runs.
		}

		on(KeyCode::Z, true, false, [this] { session.Undo(); });
		on(KeyCode::Y, true, false, [this] { session.Redo(); });
		on(KeyCode::Z, true, true, [this] { session.Redo(); });
		on(KeyCode::D, true, false, [this] { DuplicateSelection(); });
		on(KeyCode::C, true, false, [this] { CopySelection(false); });
		on(KeyCode::X, true, false, [this] { CopySelection(true); });
		on(KeyCode::V, true, false, [this] { PasteClipboard(); });
		on(KeyCode::A, true, false, [this] { SelectAll(); });
		on(KeyCode::Delete, false, false, [this] { DeleteSelection(); });
		on(KeyCode::End, false, false, [this] { PutOnGround(); });
		on(KeyCode::F2, false, false,
			[this]
			{
				StartRenaming();
			});

		// While something is being dragged it only ends that.
		if (!gui.IsMouseDown())
		{
			on(KeyCode::Escape, false, false,
				[this]
				{
					if (!plugins.GetTool().empty())
					{
						plugins.ChooseTool({});
						return;
					}

					splinePoints.empty() ? Select({}) : SelectPoints({});
				});
		}

		plugins.Shortcuts(gui);
	}

	void Editor::Say(std::string text, LogLevel level)
	{
		(level == LogLevel::Error ? std::cerr : std::cout) << "[Editor] " << text << '\n';
		status = std::move(text);
		statusLevel = level;
		statusUntil = seconds + (level == LogLevel::Info ? 5.0 : 12.0);
	}

	void Editor::SaveSettings()
	{
		if (!settingsFile.empty() && !settings.Save(settingsFile))
		{
			std::cerr << "[Editor] The editor's settings could not be written to " << PathToUtf8(settingsFile) << '\n';
		}
	}

	bool Editor::RequestClose()
	{
		if (!started || quitting || scripted)
		{
			if (started)
			{
				SaveViewCamera();
				SaveSettings();
			}

			return true;
		}

		// Asked at the end of a frame of its own, never from inside the event pump.
		Defer([this] { AskToQuit(); });
		return false;
	}

	void Editor::AskToQuit()
	{
		if (modes.IsFull())
		{
			LeaveViewMode();
		}

		SetPlayInput(false);
		const auto quit = [this]
		{
			quitting = true;
		};

		if (project && HasUnsaved())
		{
			WhenSaved(quit); // A question already.
			return;
		}

		Confirm("Quit Swim Editor?", build.IsRunning() || exporter.IsRunning() ? "What is being built or exported is cancelled." : "Everything is saved.", "Quit", quit);
	}

	void Editor::AskToClose()
	{
		if (HasUnsaved())
		{
			WhenSaved([this] { CloseProject(); });
			return;
		}

		Confirm("Close this project?", "\"" + project->Name + "\" is saved. You get back to the list of projects.", "Close Project", [this] { CloseProject(); });
	}

	// --- Projects and scenes ----------------------------------------------------------

	bool Editor::OpenProject(const std::filesystem::path& path)
	{
		std::string error;
		auto opened = Engine::Project::Load(path, &error);

		if (!opened)
		{
			Say("The project could not be opened: " + error, LogLevel::Error);
			dialogText = "The project could not be opened.\n\n" + error;
			ShowDialog(Dialog::Message);
			return false;
		}

		CloseProject();
		project = std::move(opened);
		buildResult.reset();
		SwimHost::RemoveOldCopies(project->GetPrivateFolder() / "Loaded");
		std::error_code ignored;
		codeOff = (!project->Module.empty() || std::filesystem::exists(project->GetFolder() / "Plugins", ignored)) && !IsTrusted(project->GetFolder());
		const bool hasCode = codeOff || project->Module.empty() || UseModule(project->Module);
		settings.Remember(PathToUtf8(project->GetFile()), project->Name);
		SaveSettings();

		// The folder says by itself that it is not for version control.
		std::error_code code;
		std::filesystem::create_directories(project->GetPrivateFolder(), code);

		if (!std::filesystem::exists(project->GetPrivateFolder() / ".gitignore", code))
		{
			Swim::Platform::WriteFileAtomic(project->GetPrivateFolder() / ".gitignore", "*\n");
		}

		WriteEnginePlace(project->GetFolder(), FindGameSdk(engine.GetPlatformSystem().GetFileSystem().GetExecutableDirectory()));
		assetFolder = "Assets";
		ScanAssets();
		const bool hasScene = !project->StartupScene.empty() && std::filesystem::exists(project->Resolve(project->StartupScene), code);
		recovered = ReadRecovery(GetRecoveryFolder(*project));
		const bool ok = OpenScene(hasScene ? project->StartupScene : std::string());

		Say("Opened " + project->Name + ".");

		if (!hasCode)
		{
			Build(); // Never built here, or for another engine.
		}

		plugins.ProjectOpened();

		if (codeOff)
		{
			Say("The code of " + project->Name + " is off until you say that you trust its folder.", LogLevel::Warning);
			ShowDialog(Dialog::Trust);
		}

		return ok;
	}

	void Editor::CloseProject()
	{
		if (!project)
		{
			return;
		}

		if (playing)
		{
			Stop();
		}

		SetViewMode(ViewMode::Normal);

		if (IsGameSceneActive())
		{
			engine.GetSceneSystem()->SetScene("Editor"); // At once: its code goes below.
		}

		plugins.ProjectClosing();

		moduleWaits = false;

		if (build.IsRunning())
		{
			build.Cancel();
			buildLeft = true;
		}

		liveDocument.reset();
		exportWaits = false;
		exportResult.reset();
		exporter.Cancel();

		if (opening)
		{
			engine.GetJobSystem()->Wait(opening->Job);
			opening.reset();
		}

		if (autosaveJob)
		{
			engine.GetJobSystem()->Wait(autosaveJob);
			autosaveJob = {};
		}

		SaveViewCamera();
		SaveSettings();

		if (!recovered)
		{
			ClearRecovery(GetRecoveryFolder(*project)); // Closed on purpose: nothing was lost.
		}

		recovered.reset();
		assetScan.reset();
		thumbnails.Clear();
		project.reset();
		ForgetPreviews(); // There may be a newer picture.
		launcherScanned = -1.0;
		DropStages();
		scenePath.clear();
		selection.clear();
		selectedAsset.clear();
		contentStale = true;
		session.Open({});
		UseModule("");
		engine.GetCameraSystem()->SetMainViewport({});
	}

	std::string Editor::GetSceneTitle() const
	{
		if (!shownAsset.empty())
		{
			return PathToUtf8(PathFromUtf8(shownAsset).filename());
		}

		return scenePath.empty() ? std::string("Untitled") : PathToUtf8(PathFromUtf8(scenePath).stem());
	}

	bool Editor::Save()
	{
		if (!project)
		{
			return false;
		}

		if (!shownAsset.empty())
		{
			return SaveShownAsset();
		}

		if (scenePath.empty())
		{
			ShowDialog(Dialog::SaveAs);
			return false;
		}

		return SaveTo(scenePath);
	}

	bool Editor::SaveTo(const std::string& path)
	{
		std::string error;

		if (autosaveJob)
		{
			engine.GetJobSystem()->Wait(autosaveJob);
			autosaveJob = {};
		}

		if (!SaveAll(*project, path, session, &error, &prefabs))
		{
			Say("Not saved: " + error, LogLevel::Error);
			dialogText = "The scene was not saved.\n\n" + error;
			ShowDialog(Dialog::Message);
			return false;
		}

		scenePath = path;

		if (!std::any_of(stages.begin(), stages.end(), [](const Stage& stage) { return stage.Session.IsDirty(); }))
		{
			ClearRecovery(GetRecoveryFolder(*project)); // Else it is of the scene below.
		}

		if (path.ends_with(Engine::PrefabExtension))
		{
			engine.GetUiLibrary().Reload("");
			// Prefabs with this one in them have copies of it in their files.
			auto users = prefabs.UpdateUsers(path.substr(7));

			for (const std::string& other : users)
			{
				Say("Assets/" + other + " has the change as well.");
			}

			users.push_back(path.substr(7));

			for (const std::string& scene : prefabs.RefreshScenes(project->GetScenesFolder(), users))
			{
				Say("Scenes/" + scene + " has the change as well.");
			}
		}

		autosavedRevision = session.GetRevision();

		previewAt = seconds + 0.5;

		if (project->StartupScene.empty() && path.ends_with(Engine::SceneExtension))
		{
			project->StartupScene = path;
			project->Save();
		}

		SaveViewCamera();
		ScanAssets();
		Say("Saved " + path + ".");
		return true;
	}

	void Editor::WhenSaved(std::function<void()> action)
	{
		// From the top down: each that has changes comes to be seen, and is asked about.
		const auto further = [this, action = std::move(action)]
		{
			if (std::any_of(stages.begin(), stages.end(), [](const Stage& stage) { return stage.Session.IsDirty(); }))
			{
				LeaveStage();
				WhenSaved(action);
				return;
			}

			action();
		};

		if (!project)
		{
			further();
			return;
		}

		AskToLeave(further);
	}

	void Editor::KeepWork() noexcept
	{
		try
		{
			const bool below = std::any_of(stages.begin(), stages.end(), [](const Stage& stage) { return stage.Session.IsDirty(); });

			if (project && session.IsDirty() && !recovered && !below && shownAsset.empty())
			{
				if (autosaveJob)
				{
					engine.GetJobSystem()->Wait(autosaveJob);
				}

				WriteRecovery(GetRecoveryFolder(*project), { scenePath, session.GetDocument(), session.GetAssets() });
			}
		}
		catch (...)
		{
			// The last autosave has to do.
		}
	}

	void Editor::Autosave()
	{
		if (autosaveJob && autosaveJob.IsComplete())
		{
			autosaveJob = {};
		}

		if (autosaveJob || !session.IsDirty() || !shownAsset.empty() ||
			std::any_of(stages.begin(), stages.end(), [](const Stage& stage) { return stage.Session.IsDirty(); }) || session.GetRevision() == autosavedRevision || seconds - lastAutosave < settings.AutosaveSeconds ||
			recovered || gizmo.IsDragging() || splineGrab.What != SplineGrab::Kind::None)
		{
			return;
		}

		lastAutosave = seconds;
		autosavedRevision = session.GetRevision();
		autosaveJob = engine.GetJobSystem()->ScheduleBlocking(
			[folder = GetRecoveryFolder(*project), data = RecoveryData{ scenePath, session.GetDocument(), session.GetAssets() }]
			{
				std::string error;

				if (!WriteRecovery(folder, data, &error))
				{
					std::cerr << "[Editor] The recovery copy could not be written: " << error << '\n';
				}
			});
	}

	// --- The live scene ---------------------------------------------------------------

	void Editor::EnterScene(Engine::Scene& entered)
	{
		scene = &entered;
		++scenesEntered;
		inspectedRevision = static_cast<std::uint64_t>(-1); // Types may be others now.
		ChoosePlayedScene(entered.GetName());
		gridEntity = entt::null;
		content.SetServices(entered.GetRenderServices(), &entered.GetAssetSystem(), engine.GetJobSystem());
		content.SetRoot(project ? project->GetAssetsFolder() : std::filesystem::path(),
			project ? project->GetPrivateFolder() / "Cooked" : std::filesystem::path());

		if (auto* audio = entered.GetAudio())
		{
			audio->SetProjectFiles(content.GetFiles());
		}

		engine.GetSceneSystem()->SetProject(content.GetFiles(), &types, &content);
		engine.GetUiLibrary().SetProject(content.GetFiles(), &types, &content);

		if (std::exchange(contentStale, false))
		{
			engine.GetUiLibrary().Reload(""); // Files may be others.
			content.GetData().DropFields();
			content.Clear(); // Here nothing uses it any more.
		}

		spawner = std::make_unique<Engine::SceneSpawner>(entered, types, &content, playing);
		spawner->SetMotion(animated);

		for (const auto& [path, fields] : session.GetAssets())
		{
			content.SetFields(path, fields);
		}

		if (!shownAsset.empty())
		{
			SpawnShownAsset();
		}

		const auto live = std::exchange(liveDocument, std::nullopt); // The running game goes on with new code.
		spawner->SpawnAll(live && playing ? *live : GetPlayedDocument());
		builders = types.MakeBuilders({ entered, &content, playing, playedPath.empty() ? scenePath : playedPath }, playing);

		for (auto& builder : builders)
		{
			builder->SetAnimated(animated || playing);
		}

		// Now rather than with the next frame: the scene settings may send the game elsewhere by then.
		for (std::size_t i = 0; playing && i < builders.size(); ++i)
		{
			builders[i]->Update(GetPlayedDocument(), session.GetRevision(), 0.0);
		}

		engine.GetCameraSystem()->RequestCameraCut();
	}

	void Editor::LeaveScene()
	{
		animation.SceneLeft();
		LeaveBuilders();
		spawner.reset();
		scene = nullptr;
		gridEntity = entt::null;
	}

	void Editor::LeaveBuilders()
	{
		for (auto& builder : builders)
		{
			builder->Leave();
		}

		builders.clear();
	}

	void Editor::Respawn()
	{
		engine.GetSceneSystem()->RequestReload();
	}

	void Editor::OnChanged(const ChangeSet& changes)
	{
		if (changes.Everything)
		{
			Respawn();
			return;
		}

		for (const std::string& path : changes.Assets)
		{
			// Data can be tuned while the game plays.
			if (const auto* fields = session.FindAsset(path); fields && path.ends_with(Engine::DataExtension))
			{
				content.SetFields(path, *fields);
			}
		}

		if (!spawner || playing)
		{
			return;
		}

		for (const std::string& path : changes.Assets)
		{
			if (const auto* fields = session.FindAsset(path))
			{
				content.SetFields(path, *fields);
			}
		}

		spawner->Sync(session.GetDocument(), changes.Entities);
	}

	void Editor::Play()
	{
		if (!project || playing || opening)
		{
			return;
		}

		if (!stages.empty())
		{
			// The game is played, not a part of it.
			AskToLeave(
				[this]
				{
					LeaveStage();
					Play();
				});
			return;
		}

		RegisterProjectScenes();
		content.Keep();
		playing = true;
		startPlaying = true;
		viewTarget.reset();
		viewBeforePlay = view;
		SetPlayInput(true);
		settings.Layout.Show("Scene");
		ChangeViewMode([wanted = settings.PlayView](ViewModes& modes) { modes.PlayStarted(wanted); });
		Respawn();
		std::cout << "[Editor] Play\n";
	}

	void Editor::Pause()
	{
		if (!playing || startPlaying)
		{
			return;
		}

		auto& state = engine.GetStateMachine();

		if (!engine.IsFrozen())
		{
			gamePausedItself = state.IsPaused();
			state.Pause(); // What asks for the state is told, and the rest is held all the same.
			engine.SetFrozen(true);
			SetPlayInput(false);
			return;
		}

		engine.SetFrozen(false);

		if (!gamePausedItself)
		{
			state.Resume();
		}

		SetPlayInput(true);
	}

	void Editor::Step()
	{
		if (!playing || startPlaying)
		{
			return;
		}

		if (!engine.IsFrozen())
		{
			Pause();
		}

		engine.GetClock().Step();
		engine.StepFrozen();
	}

	void Editor::Stop()
	{
		if (!playing)
		{
			return;
		}

		SetFreeCamera(false);
		engine.SetFrozen(false);
		playing = false;
		startPlaying = false;
		gameWantsMouse = false;
		SetPlayInput(false);
		ChangeViewMode([](ViewModes& modes) { modes.PlayStopped(); });
		view = viewBeforePlay;
		viewTarget.reset();
		engine.SetCameraComponentsEnabled(false);
		engine.GetClock().SetTimeScale(1.0);
		gameCode.End();

		if (auto* loading = engine.GetLoadingScreen())
		{
			loading->Cancel(); // It may be on its way to another scene of the game.
		}

		if (IsGameSceneActive())
		{
			engine.GetSceneSystem()->RequestScene("Editor");
			engine.GetStateMachine().Stop();
			std::cout << "[Editor] Stop\n";
			return;
		}

		// Stopping resets the scene, and the scene is made from the document again. Nothing the
		// game did can stay.
		if (!engine.GetStateMachine().Stop())
		{
			Respawn();
		}

		std::cout << "[Editor] Stop\n";
	}

	void Editor::SetPlayInput(bool on)
	{
		gameHasInput = on && playing && !freeCamera && !engine.IsFrozen();
		escapeAt = -1.0;

		if (engine.GetWindow() && navigation == 0)
		{
			engine.GetWindow()->SetRelativeMouseMode(IsMouseCaptured());
		}
	}

	void Editor::FeedGameInput()
	{
		const auto& source = *engine.GetInputSystem();
		const bool runs = playing && !startPlaying && !engine.IsFrozen();

		// A press on the picture gives the game the keyboard, and is the game's already.
		if (runs && !gameHasInput && !freeCamera && sceneHovered && dialog == Dialog::None && source.IsMouseButtonTriggered(MouseButton::Left))
		{
			SetPlayInput(true);
		}

		const bool on = runs && gameHasInput && dialog == Dialog::None && !gui.WantsText();
		const bool back = on && source.IsKeyTriggered(KeyCode::Escape) && source.IsShiftDown();
		Swim::Input::InputSystem::Pass pass;
		pass.Keys = on;
		pass.Pointer = on && (IsMouseCaptured() || sceneHovered);
		pass.Buttons = pass.Pointer || (on && (gameInput.IsMouseButtonDown(MouseButton::Left) || gameInput.IsMouseButtonDown(MouseButton::Right)));
		pass.Gamepads = runs; // Nothing else listens to one, so it is the game's whoever has the keyboard.
		// The editor's own.
		pass.Withheld = { KeyCode::F11, KeyCode::F10 };
		pass.WithheldPhysical = { Swim::Platform::ScanCode::F10 };

		for (const ViewMode mode : { ViewMode::Maximized, ViewMode::FullScreen })
		{
			for (const auto& key : GetViewKeys(mode))
			{
				pass.WithheldPhysical.push_back(key.PhysicalKey);
			}
		}

		if (back)
		{
			pass.Withheld.push_back(KeyCode::Escape);
			pass.WithheldPhysical.push_back(Swim::Platform::ScanCode::Escape);
		}

		if (source.IsControlDown())
		{
			pass.Withheld.push_back(KeyCode::P);
			pass.WithheldPhysical.push_back(Swim::Platform::ScanCode::P);
		}

		gameInput.Follow(source, pass);

		if (back)
		{
			SetPlayInput(false);
			inputGivenBack = true;
		}
		else if (on && IsMouseCaptured() && source.IsKeyTriggered(KeyCode::Escape))
		{
			// Most games let the pointer go now, for their menu. From one that does not it is taken.
			escapeAt = seconds;
		}
		else if (escapeAt >= 0.0 && !IsMouseCaptured())
		{
			escapeAt = -1.0;
		}
		else if (escapeAt >= 0.0 && seconds - escapeAt > 0.35)
		{
			SetPlayInput(false);
		}
	}

	bool Editor::IsHeld() const { return playing && (engine.IsFrozen() || engine.GetStateMachine().IsPaused()); }

	void Editor::SetFreeCamera(bool on)
	{
		if (freeCamera == on || !playing)
		{
			return;
		}

		auto& camera = engine.GetCameraSystem()->GetCamera();
		freeCamera = on;
		viewTarget.reset();

		if (on)
		{
			gameCamera = camera;
			view = { camera.GetPosition(), camera.GetYaw(), camera.GetPitch(), 10.0f };
		}
		else if (gameCamera)
		{
			camera = *gameCamera;
			gameCamera.reset();
		}

		engine.GetCameraSystem()->SetLateUpdateEnabled(!on);
		engine.GetCameraSystem()->RequestCameraCut();
		SetPlayInput(!on);
	}

	void Editor::LookFreely()
	{
		if (freeCamera && playing)
		{
			auto& camera = engine.GetCameraSystem()->GetCamera();
			gameCamera = camera; // It goes on from here with the next frame.
			ApplyView(camera);
		}
	}

	void Editor::SetAnimated(bool on)
	{
		if (animated == on)
		{
			return;
		}

		animated = on;

		for (auto& builder : builders)
		{
			builder->SetAnimated(on || playing);
		}

		if (playing || !scene || !spawner)
		{
			return;
		}

		// Only what moves is made anew: with its behaviours, or back in its place. What a game
		// builds from the scene can take long and stays.
		spawner->SetMotion(on);
		FindMoving();
		std::vector<std::uint64_t> ids;

		for (const auto& [id, type] : moving)
		{
			if (std::find(ids.begin(), ids.end(), id) == ids.end())
			{
				ids.push_back(id);
				spawner->Destroy(id);
			}
		}

		spawner->Sync(session.GetDocument(), ids);
	}

	void Editor::FindMoving()
	{
		const std::pair state{ session.GetRevision(), scenesEntered };

		if (movingState == state)
		{
			return;
		}

		movingState = state;
		moving.clear();

		for (const EntityRecord& record : session.GetDocument().GetEntities())
		{
			for (const auto& component : record.Components)
			{
				const Engine::TypeDesc* type = types.Find(component.Type);

				if (type && type->Options.Motion && type->FindBehavior)
				{
					moving.emplace_back(record.Id, type);
				}
			}
		}
	}

	void Editor::MoveThings(double realDelta)
	{
		if (!animated || playing || !scene || !spawner)
		{
			return;
		}

		FindMoving();

		for (const auto& [id, type] : moving)
		{
			const entt::entity entity = spawner->Find(id);

			// Not what is being worked on: its handles are where the scene says it is.
			if (!scene->IsValid(entity) || IsSelected(id))
			{
				continue;
			}

			if (Engine::Behavior* behavior = type->FindBehavior(*scene, entity))
			{
				behavior->InitIfNeeded();
				behavior->Update(realDelta);
			}
		}
	}

	// --- Selection and commands -------------------------------------------------------

	void Editor::Select(EntityIds ids)
	{
		nextSelection.emplace(std::move(ids), std::string());
	}

	void Editor::SelectAsset(std::string path)
	{
		nextSelection.emplace(EntityIds(), std::move(path));
	}

	bool Editor::IsSelected(std::uint64_t id) const
	{
		return std::find(selection.begin(), selection.end(), id) != selection.end();
	}

	void Editor::DeleteSelection()
	{
		if (activePanel == "Assets" && !selectedAsset.empty())
		{
			ShowDialog(Dialog::DeleteAsset);
		}
		else if (!playing && !splinePoints.empty() && GetEditedSpline() != 0 && activePanel == "Scene")
		{
			DeletePoints();
		}
		else if (!playing && !selection.empty())
		{
			DeleteEntities(session, selection);
			Select({});
		}
	}

	void Editor::DuplicateSelection()
	{
		if (activePanel == "Assets" && !selectedAsset.empty())
		{
			if (const std::string made = DuplicateAsset(selectedAsset); !made.empty())
			{
				AssetMade(made);
			}
		}
		else if (!playing && !selection.empty())
		{
			Select(DuplicateEntities(session, selection));
		}
	}

	void Editor::CopySelection(bool cut)
	{
		if (selection.empty())
		{
			return;
		}

		clipboard = CopyEntities(session.GetDocument(), selection);
		Swim::Platform::WindowSystem::SetClipboardText(clipboard);

		if (cut && !playing)
		{
			DeleteEntities(session, selection);
			Select({});
		}
	}

	void Editor::PasteClipboard()
	{
		if (!CanEdit())
		{
			return;
		}

		// The system's clipboard, so that entities go from one editor to another.
		const std::string text = Swim::Platform::WindowSystem::GetClipboardText();
		const std::uint64_t parent = selection.size() == 1 ? session.GetDocument().Find(selection.front())->Parent : 0;
		const EntityIds pasted = PasteEntities(session, text.empty() ? clipboard : text, parent);

		if (pasted.empty())
		{
			Say("The clipboard holds no entities.");
			return;
		}

		Select(pasted);
	}

	void Editor::SelectAll()
	{
		if (!splinePoints.empty() && GetEditedSpline() != 0)
		{
			ChooseAllPoints();
			return;
		}

		EntityIds ids;

		for (const EntityRecord& record : session.GetDocument().GetEntities())
		{
			ids.push_back(record.Id);
		}

		Select(std::move(ids));
	}

	std::uint64_t Editor::Create(EntityRecord record, std::uint64_t parent)
	{
		if (!CanEdit())
		{
			return 0;
		}

		if (parent == 0 && scenePath.ends_with(Engine::PrefabExtension))
		{
			const auto top = session.GetDocument().GetChildren(0);
			parent = top.empty() ? 0 : top.front(); // A prefab has one entity at the top.
		}

		record.Name = UniqueName(session.GetDocument(), record.Name);
		const std::uint64_t id = AddEntity(session, std::move(record), parent);
		revealEntity = id;
		Select({ id });
		return id;
	}

	Icon Editor::IconOf(const EntityRecord& record)
	{
		constexpr std::pair<const char*, Icon> icons[] = { { "Camera", Icon::Camera }, { "Light", Icon::Light }, { "Particles", Icon::Particles },
			{ "Model", Icon::Model }, { "Mesh", Icon::Mesh }, { "Spline", Icon::Spline } };

		for (const auto& [type, icon] : icons)
		{
			if (const auto* component = record.Find(type))
			{
				const Value* kind = FindField(component->Fields, "Kind");
				return icon == Icon::Light && kind && kind->AsString() == "Directional" ? Icon::Sun : icon;
			}
		}

		return Icon::Entity;
	}

	std::vector<Gui::MenuItem> Editor::MakeCreateMenu(std::uint64_t parent)
	{
		std::vector<Gui::MenuItem> items;
		const auto add = [&](const char* name, Icon icon, std::vector<std::pair<std::string, Engine::ValueObject>> components)
		{
			items.push_back({ .Label = name,
				.Enabled = CanEdit(),
				.Symbol = icon,
				.Action = [this, name = std::string(name), components, parent]
				{
					Defer(
						[this, name, components, parent]
						{
							Placement placement;

							if (parent == 0)
							{
								placement.Position = GetViewFocus();
							}

							EntityRecord record = MakeEntity(name, placement);

							for (const auto& [type, fields] : components)
							{
								record.Components.push_back(MakeComponent(*types.Find(type)));

								for (const Engine::ValueField& field : fields)
								{
									SetField(record.Components.back().Fields, field.Name, field.Item);
								}
							}

							Create(std::move(record), parent);
						});
				} });
		};
		add("Empty", Icon::Entity, {});
		items.push_back({});

		// What was added since `from`, as a menu of its own.
		const auto group = [&](const char* name, Icon icon, std::size_t from)
		{
			Gui::MenuItem menu{ .Label = name, .Enabled = CanEdit(), .Symbol = icon };
			menu.Items.assign(std::make_move_iterator(items.begin() + static_cast<std::ptrdiff_t>(from)), std::make_move_iterator(items.end()));
			items.resize(from);
			items.push_back(std::move(menu));
		};
		std::size_t from = items.size();

		for (const char* shape : { "Cube", "Sphere", "Plane", "Cylinder", "Cone", "Torus", "Capsule" })
		{
			add(shape, Icon::Mesh, { { "Mesh", { { "Shape", Value::MakeEnum(shape) } } } });
		}

		group("3D Shape", Icon::Mesh, from);
		from = items.size();

		for (const char* kind : { "Screen", "Panel", "Text", "Picture", "Button", "Bar" })
		{
			items.push_back({ .Label = std::string("UI ") + kind, .Enabled = CanEdit(), .Symbol = Icon::Inspector,
				.Action = [this, kind = std::string(kind), parent] { Defer([this, kind, parent] { CreateUi(kind, parent); }); } });
		}

		group("UI", Icon::Inspector, from);
		from = items.size();
		add("Directional Light", Icon::Sun, { { "Light", { { "Intensity", Value::MakeFloat(4.0) }, { "Kind", Value::MakeEnum("Directional") } } } });
		add("Point Light", Icon::Light, { { "Light", { { "Intensity", Value::MakeFloat(30.0) }, { "Kind", Value::MakeEnum("Point") } } } });
		add("Spot Light", Icon::Light, { { "Light", { { "Intensity", Value::MakeFloat(60.0) }, { "Kind", Value::MakeEnum("Spot") } } } });
		group("Light", Icon::Light, from);

		if (auto choices = MakePrefabChoices(parent); !choices.empty())
		{
			items.push_back({ .Label = "From Prefab", .Enabled = CanEdit(), .Symbol = Icon::Entity, .Items = std::move(choices) });
		}

		items.push_back({});
		add("Camera", Icon::Camera, { { "Camera", {} } });
		add("Particles", Icon::Particles, { { "Particles", {} } });
		add("Spline", Icon::Spline,
			{ { "Spline", { { "Points", Value::MakeList({ Value::MakeVec3(-5, 0, 0), Value::MakeVec3(0, 0, -3), Value::MakeVec3(5, 0, 0) }) } } } });
		return items;
	}

	// --- Asset files ------------------------------------------------------------------

	Editor::Asset Editor::ReadFolders(const std::filesystem::path& projectFolder)
	{
		int left = 20000; // A folder with more than that is not a project's.
		const auto scan = [&](const auto& self, const std::filesystem::path& folder, const std::string& path, int depth) -> std::vector<Asset>
		{
			std::vector<Asset> found;
			std::error_code code;

			for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, code), end;
				!code && it != end && left > 0; it.increment(code))
			{
				Asset asset;
				asset.Name = PathToUtf8(it->path().filename());
				asset.Path = path + "/" + asset.Name;

				// Hidden files, and what models are turned into: made again when it is missing.
				if (asset.Name.starts_with('.') || asset.Path == "Assets/Cooked")
				{
					continue;
				}

				--left;
				asset.Extension = Lower(PathToUtf8(it->path().extension()));
				std::error_code ignored;
				asset.IsFolder = it->is_directory(ignored);

				if (asset.IsFolder && depth < 16)
				{
					asset.Children = self(self, it->path(), asset.Path, depth + 1);
				}

				found.push_back(std::move(asset));
			}

			std::sort(found.begin(), found.end(),
				[](const Asset& a, const Asset& b)
				{
					return a.IsFolder != b.IsFolder ? a.IsFolder : Lower(a.Name) < Lower(b.Name);
				});
			return found;
		};

		Asset root;
		root.IsFolder = true;

		for (const char* top : { "Assets", "Scenes", "Source" })
		{
			std::error_code code;
			const auto folder = projectFolder / top;

			if (std::filesystem::is_directory(folder, code))
			{
				Asset asset;
				asset.Path = asset.Name = top;
				asset.IsFolder = true;
				asset.Children = scan(scan, folder, top, 0);
				root.Children.push_back(std::move(asset));
			}
		}

		return root;
	}

	void Editor::ScanAssets()
	{
		assetsScanned = seconds;
		assetScan.reset(); // One on its way may have begun before what was just done.
		materialColors.clear();
		++dataLooks;

		if (project)
		{
			assets = ReadFolders(project->GetFolder());
			assets.Name = project->Name;
		}
	}

	void Editor::WatchAssets()
	{
		if (assetScan && assetScan->Done.load(std::memory_order_acquire))
		{
			assets = std::move(assetScan->Root);
			assets.Name = project->Name;
			assetScan.reset();
			materialColors.clear(); // Files may have been changed outside.
			++dataLooks;
			assetsScanned = seconds;
		}

		if (!assetScan && seconds - assetsScanned > 1.5)
		{
			assetScan = std::make_shared<AssetScan>();
			engine.GetJobSystem()->ScheduleBlocking(
				[scan = assetScan, folder = project->GetFolder()]
				{
					scan->Root = ReadFolders(folder);
					scan->Done.store(true, std::memory_order_release);
				});
		}
	}

	const Editor::Asset* Editor::FindAsset(std::string_view path) const
	{
		const auto find = [&](const auto& self, const Asset& folder) -> const Asset*
		{
			for (const Asset& asset : folder.Children)
			{
				if (asset.Path == path)
				{
					return &asset;
				}

				if (asset.IsFolder && path.starts_with(asset.Path + "/"))
				{
					return self(self, asset);
				}
			}

			return nullptr;
		};
		return find(find, assets);
	}

	void Editor::CollectAssets(std::string_view extensions, std::vector<std::string>& paths) const
	{
		const auto visit = [&](const auto& self, const Asset& folder) -> void
		{
			for (const Asset& asset : folder.Children)
			{
				if (asset.IsFolder)
				{
					self(self, asset);
				}
				else if (!asset.Extension.empty() && (" " + std::string(extensions) + " ").find(" " + asset.Extension + " ") != std::string::npos)
				{
					paths.push_back(asset.Path);
				}
			}
		};
		visit(visit, assets);
	}

	std::string Editor::NewFileName(const std::string& folder, const std::string& stem, std::string_view extension) const
	{
		for (int i = 1;; ++i)
		{
			const std::string path = folder + "/" + stem + (i == 1 ? std::string() : " " + std::to_string(i)) + std::string(extension);
			std::error_code code;

			if (!std::filesystem::exists(project->Resolve(path), code))
			{
				return path;
			}
		}
	}

	void Editor::CreateAsset(const std::string& typeName)
	{
		const Engine::TypeDesc* type = types.Find(typeName);
		const PluginAssetKind* added = type ? nullptr : plugins.FindAssetKind(typeName); // By its extension.

		const bool clip = !type && !added && typeName == Swim::Animation::ChannelClipExtension;

		if (!type && !added && !clip)
		{
			return;
		}

		// They are found under Assets only.
		const std::string folder = assetFolder.starts_with("Assets") ? assetFolder : std::string("Assets");
		const std::string path = type ? NewFileName(folder, "New " + type->GetLabel(), type->Kind == Engine::TypeCategory::Data ? Engine::DataExtension : std::string_view(type->Options.File))
			: clip					  ? NewFileName(folder, "Animation", typeName)
									  : NewFileName(folder, added->Label.empty() ? "New" : added->Label, added->Extension);
		std::string error;

		if (!Swim::Platform::WriteFileAtomic(project->Resolve(path), type ? Engine::DumpFields(type->Kind == Engine::TypeCategory::Data ? MakeData(*type) : type->GetDefaults()) : clip ? AnimationDesk::MakeNew() : plugins.MakeAsset(typeName), &error))
		{
			Say("The file could not be made: " + error, LogLevel::Error);
			return;
		}

		assetFolder = folder;
		AssetMade(path);
	}

	std::string Editor::ImportFile(const std::filesystem::path& file, const std::string& wanted)
	{
		const std::string folder = wanted.starts_with("Assets") && !project->Resolve(wanted).empty() ? wanted : std::string("Assets");
		const std::string path = NewFileName(folder, PathToUtf8(file.stem()), PathToUtf8(file.extension()));
		std::error_code code;
		std::filesystem::create_directories(project->Resolve(folder), code);
		std::string problem;

		if (const auto made = plugins.Import(file, project->Resolve(folder), problem))
		{
			ScanAssets();
			const std::string main = made->empty() ? std::string() : project->MakeRelative(*made);

			if (main.empty() || !std::filesystem::exists(*made, code))
			{
				Say(PathToUtf8(file.filename()) + " could not be imported: " + (problem.empty() ? std::string("the plugin made no file.") : problem), LogLevel::Error);
				return {};
			}

			SelectAsset(main);
			Say("Imported " + PathToUtf8(file.filename()) + " as " + main + ".");
			return main;
		}

		std::filesystem::copy_file(file, project->Resolve(path), std::filesystem::copy_options::none, code);

		if (code)
		{
			Say(PathToUtf8(file.filename()) + " could not be copied into the project: " + std::generic_category().message(code.value()), LogLevel::Error);
			return {};
		}

		ScanAssets();
		SelectAsset(path);
		Say("Copied " + PathToUtf8(file.filename()) + " to " + folder + ".");
		return path;
	}

	bool Editor::TrashAsset(const std::string& path)
	{
		const auto from = project->Resolve(path);
		const auto trash = project->GetPrivateFolder() / "Trash";
		std::error_code code;
		std::filesystem::create_directories(trash, code);
		auto to = trash / from.filename();

		for (int i = 2; std::filesystem::exists(to, code); ++i)
		{
			to = trash / PathFromUtf8(PathToUtf8(from.stem()) + " " + std::to_string(i) + PathToUtf8(from.extension()));
		}

		std::filesystem::rename(from, to, code);

		if (code)
		{
			Say(path + " could not be moved: " + std::generic_category().message(code.value()), LogLevel::Error);
			return false;
		}

		Say("Moved " + path + " to .swim/Trash.");
		ScanAssets();

		if (selectedAsset == path)
		{
			SelectAsset({});
		}

		return true;
	}

} // namespace SwimEditor
