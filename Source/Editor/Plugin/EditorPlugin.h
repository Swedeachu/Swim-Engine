#pragma once

#include "Editor/Core/EditSession.h"
#include "Editor/Ui/Gui.h"
#include "Engine/Math/Ray.h"
#include "Engine/Systems/Animation/ChannelRig.h"
#include "Engine/Systems/Project/GameModule.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Runtime/SceneOverlay.h"
#include "Engine/Systems/Tooling/ToolServer.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

// What an editor plugin is made with (docs/Editor.md, "Plugins"). A plugin is C++ beside a
// project (<project>/Plugins/<Name>) or for all of them (Plugins/<Name> of the engine), built and
// taken over while the editor runs. It says what it adds in one function:
//
//   SWIM_PLUGIN(Counter)
//   {
//       editor.AddPanel({ .Name = "Counter", .Draw = [&editor](SwimEditor::Gui& gui, SwimEditor::Rect area) { ... } });
//   }
//
// Whatever it adds goes away with it: when it is switched off, loaded anew, or its project is
// closed. What a function needs from one frame to the next it captures (a shared_ptr), and that
// is destroyed then as well. A plugin whose code throws is switched off, with an error in the
// console. All of it runs on the main thread.
#define SWIM_PLUGIN(Name)                                                                                                                  \
	extern "C" const char* SwimPluginName()                                                                                                \
	{                                                                                                                                      \
		return #Name;                                                                                                                      \
	}                                                                                                                                      \
	extern "C" void SwimPluginRegister([[maybe_unused]] SwimEditor::PluginHost& editor)

namespace Engine
{

	class SwimEngine;
	class Scene;

}

namespace SwimEditor
{

	struct PluginPanel
	{
		std::string Name; // Also its title. Window > <Name> opens it, and it docks like any other.
		Icon Symbol = Icon::Settings;
		std::function<void(Gui& gui, Rect area)> Draw; // Once a frame while it can be seen.
	};

	struct PluginMenuItem
	{
		std::string Menu = "Tools"; // One of the editor's ("Create") or a new one.
		std::string Label;
		Icon Symbol = Icon::None;
		// A shortcut; the editor's own go first.
		Swim::Platform::KeyCode Key = Swim::Platform::KeyCode::Unknown;
		bool Control = false;
		bool Shift = false;
		std::function<void()> Action;
		std::function<bool()> Enabled; // None: always.
		std::function<bool()> Checked;
	};

	// The pointer over the scene view, for a tool.
	struct ScenePointer
	{
		Interaction Pointer;
		Point At;						// In the interface.
		Engine::Ray Ray;				// Into the scene.
		glm::vec3 Place{ 0.0f };		// What is under it: a body, the ground, the plane y = 0, or a place in the air.
		std::uint64_t Entity = 0;		// The one under it.
		bool Free = false;				// Nothing else uses it (the camera, a popup, a drag from a panel).
	};

	// A button in the toolbar. While it is chosen the pointer is the tool's, not the handles'.
	struct PluginTool
	{
		std::string Name;
		std::string Tooltip;
		Icon Symbol = Icon::Select;
		// True: it used the pointer, and nothing is selected with it.
		std::function<bool(Gui& gui, const ScenePointer& pointer)> Use;
		std::function<void(Engine::SceneOverlay& overlay)> Draw; // Lines and points in the scene, while it is chosen.
	};

	struct PluginInspector
	{
		std::string Type; // A component, scene setting or asset type, as it was registered.
		// Below its fields; takes what it needs from the top of `area`. `ids`: the entities, or 0 for
		// the scene; empty for an asset.
		std::function<void(Gui& gui, Rect& area, const std::vector<std::uint64_t>& ids)> Draw;
	};

	// Files under Assets that the editor would not know.
	struct PluginAssetKind
	{
		std::string Extension; // ".csv", in lower case.
		std::string Label;
		Icon Symbol = Icon::File;
		std::function<std::string()> Create;					 // What a new one holds; none: it cannot be made here.
		std::function<void(const std::string& path)> Open;		 // On a double click. Paths are as "Assets/a.csv".
		std::function<void(Gui& gui, Rect& area, const std::string& path)> Inspect;
	};

	struct PluginImporter
	{
		std::vector<std::string> Extensions; // Of the files that are dropped or imported: ".obj".
		// Writes what the project gets into `folder`. Returns the main file; throws what is wrong.
		std::function<std::filesystem::path(const std::filesystem::path& file, const std::filesystem::path& folder)> Import;
	};

	// What an export step may add.
	struct PluginExport
	{
		const Engine::Project& Project;
		std::map<std::string, std::vector<std::byte>> Assets; // By path in Assets: the game reads them like its own.
		std::map<std::string, std::vector<std::byte>> Files;  // Beside the program.
		std::vector<std::string> Warnings;
	};

	struct PluginExportStep
	{
		std::string Name;
		std::function<void(PluginExport& made)> Run; // Before the game is packed. Throwing stops the export.
	};

	struct PluginCommand
	{
		std::string Name;
		std::string Description;
		std::string Usage;
		std::function<void(const std::vector<std::string>& arguments)> Run; // Prints to std::cout.
	};

	// A joint of a figure in a pose, for whoever turns it by hand.
	struct PluginJoint
	{
		std::string Name;
		int Parent = -1; // In the same list.
		glm::mat4 World{ 1.0f };
		std::vector<std::string> Channels; // Those that turn or move it.
	};

	// What the Animation panel shows a clip (.swimanim) with. Without one a clip is only numbers.
	// AnimationFigure.h has the figure itself.
	struct PluginAnimationStage
	{
		std::string Folder; // The clips under it are its own: "Animations". One for a folder in there goes before it.
		Swim::Animation::ChannelRig Rig;
		float UnitSeconds = 1.0f;			 // How long a time of 1 takes in a clip that is played once.
		std::vector<std::string> Characters; // To choose from; the first at first.
		// Once a frame: the character stands in the scene, at the origin, as the clip has it at that time. It is
		// put there when it is not, and another one goes. False: it is still being read.
		std::function<bool(Engine::Scene& scene, int character, const Swim::Animation::ChannelClip& clip, float at)> Show;
		// It goes. Null: the scene it stood in is gone already.
		std::function<void(Engine::Scene* scene)> Clear;
		// The same pose as joints. Asked for many times while one is dragged.
		std::function<std::vector<PluginJoint>(int character, const Swim::Animation::ChannelClip& clip, float at)> GetJoints;
	};

	// The editor, as a plugin sees it.
	class PluginHost
	{

	  public:

		virtual ~PluginHost() = default;

		// --- What it adds, from SWIM_PLUGIN or later.

		virtual void AddPanel(PluginPanel panel) = 0;

		virtual void AddMenuItem(PluginMenuItem item) = 0;

		virtual void AddTool(PluginTool tool) = 0;

		// Drawn over the scene all the time while it is edited.
		virtual void AddOverlay(std::function<void(Engine::SceneOverlay& overlay)> draw) = 0;

		virtual void AddInspector(PluginInspector inspector) = 0;

		virtual void AddAssetKind(PluginAssetKind kind) = 0;

		virtual void AddImporter(PluginImporter importer) = 0;

		virtual void AddExportStep(PluginExportStep step) = 0;

		virtual void AddCommand(PluginCommand command) = 0; // In the console.

		// For agents (MCP). Changes go through GetSession() between Begin and Commit, as everywhere.
		virtual void AddAgentTool(Swim::Tooling::ToolDesc tool) = 0;

		virtual void AddFrame(std::function<void(double seconds)> frame) = 0; // Once a frame.

		virtual void AddExit(std::function<void()> exit) = 0; // Before it goes: end its threads here.

		// --- What it works with. The project is open for as long as the plugin is loaded.

		virtual const Engine::Project& GetProject() const = 0;

		// The open scene, and the only way to change it: undo, saving and the view follow.
		virtual EditSession& GetSession() = 0;

		virtual const Engine::TypeRegistry& GetTypes() const = 0; // The engine's and the game's.

		virtual Engine::SwimEngine& GetEngine() = 0;

		virtual const std::string& GetScenePath() const = 0; // "Scenes/Main.swimscene"; "": never saved.

		virtual bool IsPlaying() const = 0; // The session must not be changed meanwhile.

		virtual const std::vector<std::uint64_t>& GetSelection() const = 0;

		virtual void Select(std::vector<std::uint64_t> ids) = 0;

		virtual void ShowPanel(const std::string& name) = 0;

		virtual void ChooseTool(const std::string& name) = 0; // One of its own; "": back to the handles.

		virtual void OpenScene(const std::string& path) = 0; // Asks about unsaved changes.

		virtual void OpenSource(const std::string& file, int line) = 0; // In the user's code editor.

		virtual void FilesChanged() = 0; // It wrote into the project: the asset list is read again.

		virtual void Say(const std::string& text, bool error = false) = 0; // The status bar and the console.

		// After this frame's interface: where things are changed that are being drawn.
		virtual void Later(std::function<void()> action) = 0;

		virtual std::filesystem::path GetFolder() const = 0; // The plugin's own.

		virtual void AddAnimationStage(PluginAnimationStage stage) = 0;

	};

} // namespace SwimEditor
