#pragma once

#include "Editor/Core/GameBuild.h"
#include "Editor/Core/PluginManifest.h"
#include "Editor/Plugin/EditorPlugin.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace SwimEditor
{

	class Editor;

	// The plugins of the open project and those for every project: finding, building, loading them,
	// and all they add. The editor asks it for the panels, menu entries, tools and so on.
	class Plugins
	{

	  public:

		enum class State : std::uint8_t
		{
			Off,
			Waiting, // To be built or loaded.
			Building,
			On,
			Failed, // Problem says why.
		};

		struct Entry
		{
			Entry();

			~Entry();

			PluginManifest Manifest;
			bool OfProject = false;
			State Now = State::Off;
			std::string Problem;

			bool IsOn() const { return live != nullptr; } // Also while a newer one is being built.

		  private:

			friend class Plugins;

			class Host;

			std::unique_ptr<Host> live;
			std::filesystem::file_time_type loaded{}; // The library's time.
			std::filesystem::file_time_type seen{};	  // One that has just been written, and may not be whole.
			bool build = false;						  // Before it is loaded.
			bool broken = false;					  // Its description cannot be read.
		};

		explicit Plugins(Editor& editor);

		~Plugins();

		void ProjectOpened();

		void ProjectClosing(); // Everything goes.

		void Update(double seconds); // Once a frame.

		const std::vector<std::unique_ptr<Entry>>& GetEntries() const { return entries; }

		Entry* Find(std::string_view name) const;

		void Switch(const std::string& name, bool on); // Remembered for this user.

		void Reload(const std::string& name); // Builds it, and takes the new one.

		void GameBuilt(); // Those with the game's code in them are built again.

		bool IsBusy() const; // Something is still being built or loaded.

		std::string GetStep() const { return build.GetStep(); }

		// A new one that builds. False: `error`.
		bool Create(const std::string& name, bool ofProject, std::string& error);

		// --- For the editor's panels. All of it is guarded: what throws is switched off.

		const PluginPanel* FindPanel(std::string_view name) const;

		std::vector<const PluginPanel*> GetPanels() const;

		void DrawPanel(const std::string& name, Gui& gui, const Rect& area);

		std::vector<std::string> GetMenus() const;

		void AddMenuItems(const std::string& menu, std::vector<Gui::MenuItem>& items);

		void Shortcuts(Gui& gui);

		std::vector<const PluginTool*> GetTools() const;

		const std::string& GetTool() const { return tool; } // The chosen one, or "".

		void ChooseTool(std::string name) { tool = std::move(name); }

		bool UseTool(Gui& gui, const ScenePointer& pointer);

		void DrawOverlays(Engine::SceneOverlay& overlay);

		void Inspect(const std::string& type, Gui& gui, Rect& area, const std::vector<std::uint64_t>& ids);

		const PluginAssetKind* FindAssetKind(std::string_view extension) const { return FindKind(extension).second; }

		std::vector<const PluginAssetKind*> GetAssetKinds() const;

		bool InspectAsset(const std::string& path, std::string_view extension, Gui& gui, Rect& area); // False: nobody does.

		bool OpenAsset(const std::string& path, std::string_view extension);

		std::string MakeAsset(std::string_view extension);

		// None: no plugin has an importer for it. "" with `error` when it failed.
		std::optional<std::filesystem::path> Import(const std::filesystem::path& file, const std::filesystem::path& folder, std::string& error);

		void Export(PluginExport& made); // Throws what stopped it.

		// The one for a clip ("Animations/Run.swimanim"), or null.
		const PluginAnimationStage* FindAnimationStage(std::string_view clip) const;

		bool UseAnimationStage(std::string_view clip, const std::function<void(const PluginAnimationStage& stage)>& use);

		void RegisterTools(Swim::Tooling::ToolServer& server); // Those that are loaded.

		std::vector<const Swim::Tooling::ToolDesc*> GetAgentTools() const;

	  private:

		using Host = Entry::Host;

		void Scan(const std::filesystem::path& folder, bool ofProject);

		std::filesystem::path GetLibrary(const Entry& entry) const;

		bool Load(Entry& entry); // False: `Problem` says why, and what was in use still is.

		void Unload(Entry& entry);

		std::string GetKey(const Entry& entry) const; // In the settings.

		bool IsWanted(const Entry& entry) const;

		static std::filesystem::path GetSharedFolder();

		static std::string GetKeys(const PluginMenuItem& item);

		std::pair<Host*, const PluginTool*> FindTool(std::string_view name) const;

		std::pair<Host*, const PluginAssetKind*> FindKind(std::string_view extension) const;

		std::pair<Host*, const PluginAnimationStage*> FindStage(std::string_view clip) const;

		// Runs plugin code. False when it threw: it is switched off with the next Update.
		template <typename Action> bool Run(Host& host, const char* doing, Action action, Gui* gui = nullptr);

		Editor& editor;
		std::vector<std::unique_ptr<Entry>> entries;
		GameBuild build;
		std::string building; // The name of the one being built.
		std::string tool;
		double looked = 0.0;
		double now = 0.0;

	};

} // namespace SwimEditor
