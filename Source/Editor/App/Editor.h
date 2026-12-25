#pragma once

#include "Editor/App/AnimationDesk.h"
#include "Editor/App/ConsoleLog.h"
#include "Editor/App/Plugins.h"
#include "Editor/App/Settings.h"
#include "Editor/App/Thumbnails.h"
#include "Editor/Core/AssetRefs.h"
#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Editor/Core/GameBuild.h"
#include "Editor/Core/GameExport.h"
#include "Editor/Core/Gizmo.h"
#include "Editor/Core/Prefab.h"
#include "Editor/Core/Recovery.h"
#include "Editor/Core/SplineEdit.h"
#include "Editor/Core/ViewMode.h"
#include "Editor/Ui/Gui.h"
#include "Engine/Platform/Window.h"
#include "Engine/Jobs/JobSystem.h"
#include "Host/ModuleHost.h"
#include "Engine/Math/Ray.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Camera/Camera.h"
#include "Engine/Systems/Project/GameCode.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"
#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Engine/Systems/Tooling/Runtime/ToolTransports.h"
#include "Engine/Systems/Tooling/ToolServer.h"

#include <array>
#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine
{

	class SwimEngine;

}

namespace Swim::Commands
{

	class CommandRegistry;

}

namespace Engine
{
	class UiView;
}

namespace SwimEditor
{

	struct EditorOptions
	{
		std::filesystem::path Project; // Opened at once instead of the launcher.
		std::filesystem::path Script;  // Run hands-free (docs/Editor.md, "Driving the editor").
		// Switches agent access on and writes address and token to this file.
		std::filesystem::path AgentConnection;
		bool TrustProjects = false; // For tests.
	};

	// What a new scene starts with: light to see by and a camera to press Play with.
	Engine::SceneDocument MakeNewScene(const Engine::TypeRegistry& types, const std::string& name);

	// The editor: a launcher for projects, and for the open one its scene, assets and panels.
	// It lives beside the engine and does its work once a frame, before any gameplay
	// (SwimEngine::SetBeforeGameplay).
	//
	// The scene document (EditSession) is the truth. The live scene is made from it and
	// follows it; playing makes the live scene again with behaviours and physics and never
	// writes back, so stopping simply makes it once more.
	class Editor
	{

	  public:

		Editor(Engine::SwimEngine& engine, EditorOptions options);

		~Editor();

		Editor(const Editor&) = delete;

		Editor& operator=(const Editor&) = delete;

		void Frame(double realDelta);
		void KeepWork() noexcept; // Something went wrong and the program ends: a recovery copy of what is not saved.

		// The engine's only scene (EditorScene) was entered and is empty, or is about to go.
		void EnterScene(Engine::Scene& scene);

		void LeaveScene();

		// The window's close button. False: something has to be asked first.
		bool RequestClose();

	  private:

		friend class AnimationDesk;
		friend class Thumbnails;
		friend class Plugins; // Shows plugins the editor (PluginHost), and is asked by its panels.

		// --- Editor.cpp: the frame, projects, saving, playing

		struct Asset
		{
			std::string Path; // In the project: "Assets/Materials/Red.swimmat".
			std::string Name;
			std::string Extension; // Lower case, with the dot.
			bool IsFolder = false;
			std::vector<Asset> Children; // Folders first, by name.
		};

		struct UseSearch
		{
			std::vector<AssetUse> Found;
			std::atomic<bool> Done = false;
		};

		void FirstFrame();
		void PruneSelection(); // Forgets what is not in the scene any more.

		bool Prepare(); // Fonts, icons and scene helpers of the renderer there is now.

		void Defer(std::function<void()> action) { deferred.push_back(std::move(action)); }

		bool OpenProject(const std::filesystem::path& path);

		void CloseProject();


		bool Save();

		bool SaveTo(const std::string& path);

		// Runs it at once, or after asking what to do with unsaved changes.
		void WhenSaved(std::function<void()> action);

		void AskToQuit();

		void AskToClose();

		void Autosave();

		void Play();

		void Pause();

		void Stop();

		void Step();

		void OnChanged(const ChangeSet& changes);

		// Passes on what the game may hear, right after the window's input was read.
		void FeedGameInput();

		// After the scene's update: the free camera looks instead of the game's.
		void LookFreely();

		void SetFreeCamera(bool on);

		// The game has the pointer to itself: it is hidden and turns something.
		bool IsMouseCaptured() const { return playing && gameHasInput && gameWantsMouse; }

		// --- FullView.cpp: the picture larger than its panel

		void RegisterViewKeys();

		std::vector<Swim::Input::InputBinding> GetViewKeys(ViewMode mode) const;

		std::string GetViewKeyName(ViewMode mode) const; // As it is bound now; "" for none.

		bool IsViewKeyPressed(ViewMode mode) const;

		bool UseViewKeys(); // Also while the game has the keyboard. True: one was pressed.

		void SetViewMode(ViewMode mode);

		void ToggleViewMode(ViewMode mode);

		void LeaveViewMode(); // One step back.

		void ChangeViewMode(const std::function<void(ViewModes&)>& change);

		void ShowPanel(const std::string& panel); // To be seen: also out of an enlarged picture.

		void SetPlayView(ViewMode mode); // When Play starts; kept in the settings.

		void DrawNotice(double realDelta); // Which key leads out.

		void FollowFocus();

		// --- Playing

		bool IsHeld() const; // Paused by the editor or by the game.

		void SetAnimated(bool on);

		void FindMoving(); // What moves by itself in the edited scene, into `moving`.

		void MoveThings(double realDelta); // What moves by itself, in the edited scene.

		// The bar over the picture: nothing of the editor's lies on the picture while it plays.
		void SceneStrip(Rect bar);

		void Respawn(); // Makes the live scene anew at the start of the next frame.

		void SetPlayInput(bool on);

		void Shortcuts();

		void ChooseTool(Tool wanted); // The handles; a plugin's tool is put away.

		void Say(std::string text, LogLevel level = LogLevel::Info); // Status bar and log.

		static Asset ReadFolders(const std::filesystem::path& projectFolder);

		void ScanAssets(); // Now, after the editor changed files itself.

		void WatchAssets(); // Every now and then on a helper thread, for changes made outside.

		void SaveSettings();

		std::string GetSceneTitle() const;

		// --- Files.cpp

		// In the project; "" makes a new one. The file is read on a helper thread: the scene is
		// there some frames later (`opening`), and openProblem says why it is not. False: nothing
		// was begun.
		bool OpenScene(const std::string& path);

		void FinishOpening(bool wait);

		void SceneOpened();

		// Every scene of the project can be gone to by the game that plays.
		void RegisterProjectScenes();

		void ChoosePlayedScene(const std::string& entered);

		// The document the running scene was made from.
		const Engine::SceneDocument& GetPlayedDocument() const { return playedDocument ? *playedDocument : session.GetDocument(); }

		// The panels show the scene that is edited; the game is in another one.
		bool PlaysAnother() const { return playing && (playedDocument.has_value() || !scene); }

		// The scene that runs is one of the game's own, in C++ (TypeRegistry::SceneClass).
		bool IsGameSceneActive() const { return started && !scene; }

		bool MoveProjectAsset(const std::string& from, const std::string& to, std::string& error);

		// --- AssetMenu.cpp: making files and doing things with them, by right click and by dragging

		std::vector<Gui::MenuItem> MakeNewAssetMenu(const std::string& folder); // What can be made in there.

		void OpenAssetMenu(const std::string& path); // Of a file or folder, where the pointer is.

		void DrawAssetMenus();

		void AssetMade(const std::string& path); // Shows the new file, its name ready to be written.

		void CreateFolder();

		void CreateScene();

		void CreateEntityPrefab();

		void StartRenamingAsset(const std::string& path);

		// The name of a file that is being renamed. False: it is not this one.
		bool AssetNameField(const Rect& area, const std::string& path);

		std::string DuplicateAsset(const std::string& path); // The new path; "" when it failed.

		void ShowInExplorer(const std::string& path);

		void ShowUses(const std::string& path);

		// An instance of a prefab, or an entity with a model or picture. 0: files of this kind cannot be
		// put in a scene, and the status says so.
		std::uint64_t PlaceAsset(const std::string& path, const Placement& placement, std::uint64_t parent);

		void DropAssetOnEntity(const Rect& area, std::uint64_t id); // Under it; 0: at the top.

		std::vector<Gui::MenuItem> MakePrefabChoices(std::uint64_t parent);

		// --- DataAssets.cpp

		// The type of an asset with fields: by its ending, or by what the file says. Null: none.
		const Engine::TypeDesc* GetAssetType(const std::string& path) const;

		std::string GetDataTypeName(const std::string& path) const; // Also of one that no code here has.

		Color GetDataColor(const Engine::TypeDesc* type) const;

		std::vector<Gui::MenuItem> MakeDataMenu(const std::string& folder);

		void RegisterDataTools();

		bool MakePrefab(std::uint64_t id, const std::string& folder, std::string* error = nullptr);

		bool ApplyPrefab(std::uint64_t root);

		std::vector<Gui::MenuItem> MakePrefabMenu(std::uint64_t id);

		void UpdatePreview();

		// --- Stage.cpp: a prefab or an asset by itself, over the scene

		static bool HasStage(std::string_view extension); // Files of this kind can be looked at so.

		void OpenStage(const std::string& path);

		void ShowStage(const std::string& path);

		void PushStage(); // What is open now waits below; `session` is a new one.

		void LeaveStage(); // At once, and what is not saved is lost.

		void DropStages();

		void GoBack(); // Asks before something is lost.

		void AskToLeave(std::function<void()> action); // Only about what is on top.

		void ListenToSession();

		bool HasUnsaved() const; // Here or below.

		bool SaveShownAsset();

		void SpawnShownAsset();

		bool ShownAssetView(const Rect& area);

		void StageBar(Rect& bar);

		// --- UiStage.cpp: interfaces made of entities

		bool IsUiStage() const; // The prefab that is open is one.

		Rect GetUiArea() const;

		void SetUiOptions();

		Engine::UiView* GetUiOf(std::uint64_t id, Swim::UI::UiNodeId& node);

		std::optional<Rect> GetUiRect(std::uint64_t id); // On the editor's own canvas.

		std::uint64_t PickUi(Point at);

		void ChangeUi(std::uint64_t id, Point move, int sideX, int sideY, const std::string& key);

		bool UseUi(const Interaction& it);

		void PlayUi(const std::string& cue); // "Enter", "Exit", or one of its cues.

		std::vector<Gui::MenuItem> MakeAspectMenu();

		std::vector<Gui::MenuItem> MakeMotionMenu();

		const char* GetAspectName() const;

		Engine::EntityRecord MakeUi(const std::string& kind) const;

		std::uint64_t CreateUi(const std::string& kind, std::uint64_t parent);

		bool CreateUiPrefab();

		// Entities can be made and changed.
		bool CanEdit() const { return !playing && shownAsset.empty(); }

		// --- Export.cpp

		std::string GetExportFolder() const;

		bool StartExport(const std::string& folder); // Builds first. exportResult says how it went.

		void RunExport();

		void CancelExport();

		void UpdateExport();

		void ExportDialog();

		// --- GameCode.cpp

		// Takes the C++ of the open project from its Binaries folder ("": none). False: moduleError
		// says why, and what was in use still is.
		bool UseModule(const std::string& name);

		void RemoveModuleTypes();

		// Makes the project's baked assets (docs/Baking.md): builds its baker and runs it.
		void MakeAssets(std::vector<std::string> words = {});

		bool HasBaker() const;

		bool TakeNewModule(); // After a build, also while playing.

		// The document with the values the running game has now.
		Engine::SceneDocument ReadLiveScene() const;

		std::filesystem::path GetModuleFile(const std::string& name) const;

		void Build(bool program = false); // `program`: also the one an export ships.

		void UpdateBuild();

		bool AddGameCode(); // To a project that has none.

		void OpenSource(const SourcePlace& place);

		// --- PluginsPanel.cpp

		void PluginsPanel(Rect area);

		void NewPluginDialog();

		// Whether the code of a project in this folder may run without asking.
		bool IsTrusted(const std::filesystem::path& folder) const;

		void Trust(const std::filesystem::path& folder); // Kept in the settings.

		void TrustProject(); // The user said yes: the code of the open one is built and loaded.

		// --- AgentTools.cpp

		bool StartAgentAccess();

		void StopAgentAccess();

		void PumpAgents(); // Runs what agents asked for.

		std::string GetAgentCommand() const; // Holds the token.

		void AgentDialog();

		void RegisterTools();

		// Throws for a tool call that cannot be done now.
		void ToolNeeds(bool editing) const;

		std::uint64_t ToolEntity(const Swim::Tooling::Json& which) const; // By id or name.

		EntityIds ToolEntities(const Swim::Tooling::Json& which) const;

		Swim::Tooling::Json ToolEntityJson(const Engine::EntityRecord& record, bool fields) const;

		void ToolApply(Engine::EntityRecord& record, const Swim::Tooling::Json& json) const;

		// Every field of a material; `onDisk` gets what is there now.
		Engine::ValueObject ToolMaterial(const std::string& path, Engine::ValueObject* onDisk) const;

		// One transaction: all of it, or nothing when it throws.
		template <typename Action> auto ToolEdit(const std::string& label, Action action);

		void Screenshot(const Swim::Tooling::Json& arguments, std::function<void(Swim::Tooling::Json)> reply, std::function<void(std::string)> fail);

		Swim::Tooling::Json BuildAnswer() const;

		// An engine console command; its answer also goes to the console.
		std::vector<std::string> RunCommand(const std::string& line, bool& ok);

		// --- Selection: entities, or one asset. Changes take effect at the end of the frame.

		void Select(EntityIds ids);

		void SelectAsset(std::string path);

		bool IsSelected(std::uint64_t id) const;

		void DeleteSelection();

		void DuplicateSelection();

		void CopySelection(bool cut);

		void PasteClipboard();

		void SelectAll();

		void FrameSelection();

		std::uint64_t Create(Engine::EntityRecord record, std::uint64_t parent);

		std::vector<Gui::MenuItem> MakeCreateMenu(std::uint64_t parent);

		static Icon IconOf(const Engine::EntityRecord& record);

		// --- Shell.cpp: bars, docking, dialogs, launcher

		void MenuBar(Rect bar);

		void Toolbar(Rect bar);

		void StatusBar(Rect bar);

		void Docks(const Rect& area);

		void DrawNode(DockNode& node, const Rect& area, const std::string& name);

		void DrawTabs(DockNode& node, const Rect& area, DockFloat* floating);

		void DrawFloating(DockFloat& floating, const Rect& area);

		void DropPanels(const Rect& area);

		void Panel(const std::string& name, const Rect& area);

		void Dialogs();

		void NewProjectDialog();

		void SaveAsDialog();

		void OpenSceneDialog();

		void PreferencesDialog();

		void ProjectSettingsDialog();

		void ShortcutsDialog();

		void CloseDialog();

		bool CreateProject(const std::filesystem::path& folder, const std::string& name, std::string& error);

		void BrowseForProject();

		// "Label   [ value ]" rows of dialogs: the part for the control.
		Rect FormRow(Rect& area, std::string_view label);

		// --- Launcher.cpp

		void Launcher();

		struct Picture
		{
			Swim::Tooling::Image Pixels;
			std::atomic<bool> Read = false;
			Engine::MeshLibrary::TextureHandle Texture;
			std::uint64_t Serial = 0; // Of the renderer that has it.
		};

		const Picture* GetPreview(const std::string& projectFile); // Null: none yet.

		void ForgetPreviews();

		void FindSampleProjects(); // Those that lie with the engine.

		// --- Panels

		void EntitiesPanel(Rect area);

		void EntityMenu(std::string_view popup);

		void BuildTree();

		void ClickEntity(std::uint64_t id, std::size_t row);

		void EntityKeys();

		void StartRenaming();

		void GiveMaterial(std::uint64_t id, const std::string& path); // A path in the project.

		Color MaterialColor(const std::string& path);

		void OpenAsset(const Asset& asset);

		void SetDefaultScene(const std::string& path);

		void DropOnFolder(const Asset& folder, const Rect& area); // A file dragged on it moves there.

		void InspectorPanel(Rect area);

		float InspectEntities(Rect area);

		float InspectAsset(Rect area);

		// What a control for a field did.
		struct FieldEdit
		{
			std::string Field;
			Engine::Value New;
			int Part = -1; // Of a vector: the number that was changed; -1: all of it.
			EditResult Result;
		};

		// `values` are the fields of each thing shown.
		std::optional<FieldEdit> Fields(Rect& area, const Engine::TypeDesc& type, std::span<const Engine::ValueObject> values);

		FieldEdit FieldControl(const Rect& area, const Engine::TypeDesc& type, const Engine::FieldDesc& field, const Engine::Value& shown, bool mixed);

		FieldEdit ListControl(Rect& area, Rect row, const Engine::TypeDesc& type, const Engine::FieldDesc& field, const Engine::Value& shown);

		// A part with fields of its own, or a list of them: each folds, its fields under it.
		FieldEdit StructControl(Rect& area, Rect row, const Engine::FieldDesc& field, const Engine::Value& shown);

		FieldEdit ReferenceControl(const Rect& area, const Engine::FieldDesc& field, const Engine::Value& shown, bool mixed);

		bool KeepsAlpha(const Engine::TypeDesc& type, const Engine::FieldDesc& field);

		// The bar over a component's fields. False: folded.
		bool SectionHeader(Rect& area, const std::string& label, Icon icon, bool menu);

		void InspectType(Rect& area, const Engine::TypeDesc& type, const EntityIds& ids, const std::vector<const Engine::EntityRecord*>& records);

		void PrefabBar(Rect& area, std::uint64_t id);

		Engine::ValueObject GetShownFields(const Engine::TypeDesc& type, const Engine::EntityRecord& record) const;

		const std::vector<Engine::ValueObject>& GetShownValues(const Engine::TypeDesc& type, const EntityIds& ids,
			const std::vector<const Engine::EntityRecord*>& records);

		void AddComponentButton(Rect& area, const EntityIds& ids, const std::vector<const Engine::EntityRecord*>& records);

		void AssetsPanel(Rect area);

		bool AssetThumbnail(const Rect& area, const Asset& asset); // False: its icon goes there.

		float FolderRows(Rect& area, const Asset& folder, int depth);

		void ConsolePanel(Rect area);

		void HistoryPanel(Rect area);

		const Asset* FindAsset(std::string_view path) const;

		void CollectAssets(std::string_view extensions, std::vector<std::string>& paths) const; // Paths under Assets.

		std::string NewFileName(const std::string& folder, const std::string& stem, std::string_view extension) const;

		void CreateAsset(const std::string& type); // A small text asset with its defaults.

		// Its path in the project; "" when it could not be copied (status says why).
		std::string ImportFile(const std::filesystem::path& file, const std::string& folder);

		bool TrashAsset(const std::string& path);

		// --- SceneView.cpp

		void ScenePanel(const Rect& whole);

		void UpdateCamera(double realDelta);

		void DrawSceneOverlay();

		void Navigate(const Rect& area, double realDelta);

		std::optional<Gizmo::Frame> GetGizmoFrame(); // None: there are no handles now.

		void BeginGizmo(Point at);

		void UseGizmo();

		Engine::OverlayView GetOverlayView() const;

		Point ToView(Point at) const; // Pixels of the picture.

		static bool HasBody(const Engine::EntityRecord& record); // It can be seen without an icon.

		bool HasIcon(const Engine::EntityRecord& record);
		bool IsIconNear(const Engine::EntityRecord& record, float away);

		void DrawEntityIcons();

		void DrawCollider(Engine::SceneOverlay& overlay, const Engine::EntityRecord& record, const glm::mat4& matrix, const glm::mat3& turn) const;

		void UpdateGrid(bool wanted);

		std::uint64_t PickEntity(Point at, float* distance = nullptr);

		Engine::Ray PointerRay(Point at) const;

		glm::vec3 GetViewFocus(); // Where new things go.

		glm::vec3 PlaceAt(Point at); // On what is under the pointer, or the ground.

		void DropAsset(const std::string& path, Point at);

		Point Project(const glm::vec3& world, bool& visible) const;

		glm::mat4 LiveMatrix(std::uint64_t id) const; // From the live scene while playing.

		void OrientationWidget(const Rect& area);

		// The nearest entity with a body a ray meets, but for one; 0 for none.
		std::uint64_t PickBody(const Engine::Ray& ray, float& distance, std::uint64_t except = 0);

		// The ground the scene builders made, along a ray. They have no entity for it.
		std::optional<float> MeetGround(const Engine::Ray& ray) const;

		// --- SplineTool.cpp

		struct Curve
		{
			Engine::Spline Source;
			glm::mat4 World{ 1.0f };
			Engine::SplineCurve Line; // In the world.
		};

		// What a field that counts along a spline stands for.
		struct PlaceMark
		{
			std::uint64_t Entity = 0;
			std::uint64_t Spline = 0;
			std::string Type;
			std::string Field;
			float Place = 0.0f;
			Engine::SplineCurve::Sample At;
		};

		// What the pointer is on, or drags.
		struct SplineGrab
		{
			enum class Kind : std::uint8_t
			{
				None,
				Point,
				In,
				Out,
				Width,
				Line,
				Place,
			};

			Kind What = Kind::None;
			std::uint64_t Entity = 0; // The spline.
			std::size_t Point = 0;
			float Along = 0.0f; // Line: metres.
			PlaceMark Mark;
			glm::vec3 Start{ 0.0f };
			SwimEditor::Point From; // Of the pointer.
			bool Moved = false;
		};

		void UpdateCurves();

		const Curve* GetCurve(std::uint64_t id); // Null: it has no spline.

		std::uint64_t GetEditedSpline();

		void SelectPoints(PointIds points);

		void ChooseAllPoints();

		float GetSplineWidth(std::uint64_t id, std::size_t point); // 0: a line without a width.

		std::vector<PlaceMark> GetPlaceMarks(std::uint64_t id);

		glm::vec3 GetMarkPosition(const Engine::EntityRecord& record);

		std::optional<float> GetGroundAt(const glm::vec3& at, std::uint64_t except);

		void GroundPoints(Engine::Spline& spline, const PointIds& points, const glm::mat4& world, std::uint64_t id);

		void PutOnGround(); // The chosen points, or the selected entities.

		std::optional<std::pair<float, float>> PickCurve(const Curve& curve, Point at);

		SplineGrab FindSplineGrab(Point at);

		bool UseSplineTool(const Interaction& it, bool free);

		// Over a dot of the spline that goes before the arrows, which can be all over it.
		bool IsOverSplineDot(Point at);

		void DragSpline(Point mouse);

		void TurnSpline(const Gizmo::Change& change);

		std::optional<Gizmo::Frame> GetPointsFrame();

		void InsertPoint(std::uint64_t id, float along);

		void DeletePoints();

		void DrawSplines(Engine::SceneOverlay& overlay);

		void DrawSplinePoints();

		void InspectSpline(Rect& area);

		std::optional<Point> FindSplinePoint(const std::string& what);

		void LeaveBuilders();

		std::vector<std::string> CollectProblems() const;

		// --- Automation.cpp

		void RunScriptFile(const std::filesystem::path& file);

		void RunScript(); // The next step, once a frame.

		void ScriptLine(const std::vector<std::string>& words);

		void ScriptFailed(const std::string& what);

		std::optional<Point> ScriptPoint(const std::string& text, Point from);

		void ScriptPointer(Swim::Platform::InputEventType type, Point at, Swim::Platform::MouseButton button, float wheel = 0.0f);

		void ScriptKey(const std::string& chord, bool down);

		std::string ScriptValue(const std::vector<std::string>& what) const;

		static Swim::Platform::KeyCode ScriptKeyCode(const std::string& name);

		Engine::SwimEngine& engine;
		EditorOptions options;
		Engine::TypeRegistry types;
		Engine::SceneContent content;
		EditorSettings settings;
		std::filesystem::path settingsFile;
		ConsoleLog log;

		std::optional<Engine::Project> project;
		std::string scenePath; // In the project; "" while it was never saved.
		EditSession session;
		PrefabLibrary prefabs; // As the open scene was last brought up to.

		struct Opening
		{
			std::string Path;
			double Since = 0.0;
			std::optional<Engine::SceneDocument> Document;
			PrefabLibrary Prefabs;
			std::size_t Changed = 0;
			std::string Error;
			Swim::Jobs::JobHandle Job;
			std::atomic<bool> Done = false;
		};

		std::shared_ptr<Opening> opening;
		std::string openProblem; // Of the last one.
		std::set<std::string> registeredScenes;
		std::string enteredScene;
		std::string playedPath;
		std::optional<Engine::SceneDocument> playedDocument; // The game went to another scene.
		GameExport exporter;
		bool exportWaits = false; // For the build.
		bool buildsProgram = false; // The last build, or the one that runs.
		bool buildsAssets = false;	// The same.
		std::string exportFolder;
		std::optional<ExportResult> exportResult; // Of the last one.
		std::unique_ptr<Engine::SceneSpawner> spawner;
		std::vector<std::unique_ptr<Engine::SceneBuilder>> builders; // Of the live scene.
		std::vector<std::string> sceneProblems;						 // What they find wrong with it.
		std::vector<std::string> usefulSettings;					 // Kinds the inspector shows for the scene,
		std::pair<std::uint64_t, std::uint64_t> usefulState{ ~0ull, 0 }; // at these revisions of document and types.
		Engine::GameCode gameCode;									 // What the module has beside types.
		bool moduleWaits = false;									 // A new one is built, and the old one's own scene runs.
		Engine::Scene* scene = nullptr;
		EntityIds selection;
		std::string selectedAsset;
		std::optional<std::pair<EntityIds, std::string>> nextSelection;
		std::vector<std::function<void()>> deferred;
		bool started = false; // The first frame has run.
		bool playing = false;
		bool contentStale = false; // What the scene before showed is let go when it is left.
		bool startPlaying = false; // The running scene is being made.
		std::string module; // The one in use.
		std::string moduleError;
		SwimHost::GameModuleLoader modules;
		GameBuild build;
		AnimationDesk animation{ *this };
		Thumbnails thumbnails{ *this };
		Plugins plugins{ *this };
		bool codeOff = false; // The open project's folder is not trusted: none of its code runs.
		bool buildLeft = false;	  // The project it is for was closed.
		bool buildQueued = false; // For the project that is open now.
		std::vector<GameBuild::Line> buildLines; // Of the last one.
		std::optional<GameBuild::Result> buildResult; // Of the last one.
		std::optional<Engine::SceneDocument> liveDocument; // Spawned next, instead of the document.

		std::unique_ptr<Swim::Tooling::ToolServer> agentServer;
		Swim::Tooling::HttpToolTransport agentTransport;
		std::vector<std::function<bool()>> agentWaits; // Asked every frame until they are true.
		std::string agentLast;						   // The tool used last.
		double agentLastTime = 0.0;
		bool shooting = false;

		Gui gui;
		IconAtlas icons;
		Engine::MeshLibrary::TextureHandle iconTexture;
		std::uint64_t rendererSerial = 0;
		float interfaceScale = 1.0f;
		double seconds = 0.0;
		std::string activePanel = "Scene"; // The one clicked last: what Delete and arrows act on.
		std::string status;
		LogLevel statusLevel = LogLevel::Info;
		double statusUntil = 0.0;
		std::string windowTitle;

		// Panels
		std::string entityFilter;

		struct TreeRow
		{
			std::uint64_t Id = 0;
			int Depth = 0;
			bool Folder = false;
		};

		std::vector<TreeRow> treeRows; // What is unfolded.
		std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> treeChildren;
		std::uint64_t treeRevision = 0;
		std::unordered_set<std::uint64_t> foldedEntities;
		std::string renamingAsset;
		std::string renameAssetText;
		bool renameAssetFresh = false;
		bool renameAssetSeen = false;
		bool usesFresh = false;
		std::string usesOf;
		Point usesAt;
		std::shared_ptr<UseSearch> useSearch;

		struct KnownData
		{
			std::int64_t Time = 0;
			std::uint64_t Looked = 0; // dataLooks when the file's time was asked last.
			std::string Type;
		};

		mutable std::unordered_map<std::string, KnownData> knownData;
		std::uint64_t dataLooks = 0; // Raised when the files may have changed.
		std::uint64_t renaming = 0;
		std::uint64_t renameNext = 0;
		bool renameFresh = false;
		bool renameSeen = false;
		std::string renameText;
		std::uint64_t selectionAnchor = 0;
		std::uint64_t revealEntity = 0;
		std::uint64_t inspectedRevision = static_cast<std::uint64_t>(-1);
		EntityIds inspectedIds;
		std::map<std::string, std::vector<Engine::ValueObject>> inspectedValues; // By type.
		std::vector<std::string> inspectedOverrides; // Of the one entity that is selected.
		std::string componentFilter;
		std::string choiceFilter;
		bool choiceFresh = false;
		std::map<std::string, bool> alphaFields;
		std::string clipboard; // Where the system has none.
		Asset assets;
		double assetsScanned = -10.0;

		struct AssetScan
		{
			Asset Root;
			std::atomic<bool> Done = false;
		};

		std::shared_ptr<AssetScan> assetScan;
		std::string assetFolder = "Assets";
		std::string assetFilter;
		std::string menuAsset; // The file the open menu is about.
		float foldersHeight = 0.0f;
		std::map<std::string, Color, std::less<>> materialColors;
		std::string consoleFilter;
		std::string consoleInput;
		bool showLevels[3]{ true, true, true };
		std::int64_t selectedLine = -1;
		std::vector<std::size_t> shownLines;
		std::size_t historySeen = 0;
		bool consoleFollows = true;

		// Dialogs
		enum class Dialog : std::uint8_t
		{
			None,
			Unsaved,
			NewProject,
			SaveAs,
			OpenScene,
			Recover,
			Preferences,
			ProjectSettings,
			Shortcuts,
			DeleteAsset,
			Export,
			Agents,
			NewPlugin,
			Trust,
			Confirm,
			Message,
		};

		void ShowDialog(Dialog which);

		// Asks before something that cannot be taken back.
		void Confirm(std::string title, std::string text, std::string choice, std::function<void()> action);

		Dialog dialog = Dialog::None;
		std::string dialogText;
		std::string dialogText2;
		std::string dialogError;
		bool dialogFresh = false; // Its first frame.
		std::function<void()> dialogAction;
		std::string dialogTitle;  // Confirm: the question,
		std::string dialogChoice; // and what the button that does it says.
		std::optional<RecoveryData> recovered;

		double launcherScanned = -1.0;
		std::vector<RecentProject> launcherExtra; // Projects that lie with the engine.
		std::vector<std::string> launcherMissing;
		std::string launcherFilter;
		std::map<std::string, std::shared_ptr<Picture>> previews;

		struct PreviewShot
		{
			std::filesystem::path File;
			std::filesystem::path Target;
			std::filesystem::path View; // The same, for its thumbnail.
			bool Asked = false;
			bool Working = false;
			std::atomic<bool> Done = false;
		};

		std::shared_ptr<PreviewShot> previewShot;
		double previewAt = 0.0; // When the next picture is taken; 0: none is wanted.

		struct DockTarget
		{
			std::string Panel; // One that is in the stack.
			Rect Strip;
			Rect Body;
			bool Floating = false;
		};

		std::vector<DockTarget> dockTargets;

		// The scene view
		struct ViewCamera
		{
			glm::vec3 Position{ 9.0f, 6.0f, 11.0f };
			float Yaw = 39.0f;
			float Pitch = -22.0f;
			float Distance = 12.0f; // To what it turns around.
		};

		static ViewCamera LookFrom(const glm::vec3& position, const glm::vec3& at);

		void LoadViewCamera();

		void SaveViewCamera();

		void ApplyView(Engine::Camera& camera) const;

		ViewCamera view;

		struct Stage
		{
			EditSession Session;
			std::string ScenePath;
			PrefabLibrary Prefabs;
			ViewCamera View;
			EntityIds Selection;
			std::unordered_set<std::uint64_t> Folded;
		};

		std::vector<Stage> stages;	// What waits below, the scene first.
		std::string shownAsset;		// In the project: an asset is shown instead of a scene.
		EntityIds shownEntities;	// What it is shown with. The document knows nothing of them.

		struct UiDrag
		{
			std::uint64_t Id = 0;
			int SideX = 0;
			int SideY = 0;
			Point From;
			Point Done; // What of it the document has.
			bool Waits = false; // Not moved yet: it may be a click.
		};

		std::optional<UiDrag> uiDrag;
		int uiAspect = 0;
		std::optional<ViewCamera> viewTarget; // Gliding there.
		bool framePrefab = false; // One was opened for the first time.
		Rect sceneArea;
		bool sceneVisible = false;
		bool freeCamera = false; // Look around while playing.
		std::optional<Engine::Camera> gameCamera; // The game's own, while the free one is looked through.
		bool gameHasInput = false;
		bool sceneHovered = false; // Nothing lies over the picture where the pointer is.
		double escapeAt = -1.0;	   // The game was given Escape while it had the pointer locked.
		bool gamePausedItself = false; // Before the editor held it.
		bool animated = false;	   // Things that move by themselves do so in the edited scene.
		std::vector<std::pair<std::uint64_t, const Engine::TypeDesc*>> moving; // Behaviours it runs then,
		std::pair<std::uint64_t, std::uint64_t> movingState{ ~0ull, 0 };	   // as of this revision and scene.
		std::uint64_t scenesEntered = 0;
		Swim::Platform::WindowMode modeBefore = Swim::Platform::WindowMode::Windowed; // The window's, before the full view.
		ViewModes modes;
		ViewNotice notice;
		bool inputGivenBack = false; // By Shift+Esc in this frame.
		bool inputWaits = false;	 // The game had the input when the window lost the focus.
		double focusBack = -1.0;
		int navigation = 0; // 1 fly, 2 pan, 3 orbit.
		Tool tool = Tool::Move;
		bool worldAxes = true;
		Gizmo gizmo;

		struct GizmoTarget
		{
			std::uint64_t Id = 0;
			glm::mat4 World{ 1.0f };
			glm::mat4 Parent{ 1.0f };
			Placement Local;
		};

		std::vector<GizmoTarget> gizmoTargets;
		std::unordered_set<std::uint64_t> parents; // Entities with others under them, and 0.
		std::uint64_t parentsRevision = 0;
		float iconReach = 1.0e30f;
		ViewCamera viewBeforePlay;
		// The handles' place is an average over the selection: found once, until something changes.
		std::optional<Gizmo::Frame> shownFrame;
		std::uint64_t shownFrameRevision = 0;
		EntityIds shownFrameIds;
		std::pair<Tool, bool> shownFrameTool{};
		Gizmo::Frame gizmoFrame; // When the drag began.
		bool gizmoEnding = false;
		std::map<std::uint64_t, Curve> curves;
		std::uint64_t curvesRevision = static_cast<std::uint64_t>(-1);
		std::unordered_map<std::uint64_t, glm::vec3> markPositions; // Of those that are not where their Transform is.
		std::uint64_t markRevision = static_cast<std::uint64_t>(-1);
		std::uint64_t splineEntity = 0;
		PointIds splinePoints;		 // The chosen ones of it.
		SplineGrab splineHover;
		SplineGrab splineGrab;		 // Being dragged.
		Engine::Spline splineStart; // When the drag began.
		std::vector<float> splineWidths;
		std::string gizmoReadout;
		double engineDelta = 0.0;
		double worstDelta = 0.0; // Since somebody asked.
		bool gameWantsMouse = false;
		std::optional<Point> marquee;
		Swim::Input::InputSystem gameInput;
		Engine::MeshLibrary::MeshHandle gridMesh;
		Engine::MeshLibrary::TextureHandle gridTexture;
		std::uint32_t gridMaterial = 0;
		entt::entity gridEntity = entt::null;
		bool gridReady = false;

		// Saving in the background
		double lastAutosave = 0.0;
		std::uint64_t autosavedRevision = 0;
		Swim::Jobs::JobHandle autosaveJob;
		bool quitting = false;

		// Driving it from a script
		std::deque<std::vector<std::string>> script;
		int scriptWait = 0;
		int scriptFailures = 0;
		bool scripted = false;
		std::deque<std::function<void()>> scriptSteps;

	};

} // namespace SwimEditor
