#include "Editor/App/Plugins.h"

#include "Editor/App/Editor.h"
#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Input/InputNames.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/SwimEngine.h"
#include "SwimEditorId.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <iostream>
#include <list>

namespace SwimEditor
{

	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		constexpr const char* OwnPanels[] = { "Entities", "Scene", "Inspector", "Assets", "Console", "History", "Plugins", "Animation" };

		using PluginRegister = void (*)(PluginHost* editor);

		std::string CheckPlugin(const Engine::SwimModuleInfo* info, const std::string& name)
		{
			const std::string id = std::string(SwimHost::GetEngineId()) + "-" SWIM_EDITOR_ID;

			if (!info || info->Magic != Engine::EditorPluginMagic)
			{
				return "It is not an editor plugin.";
			}

			if (info->Version != Engine::GameModuleVersion || id != info->EngineId)
			{
				return "It was built against another version of the editor. Build it again; if that does not help, the engine's sources are newer than this program: build that first.";
			}

			return name == info->Game ? std::string() : "It holds the plugin '" + std::string(info->Game) + "', not '" + name + "' (SWIM_PLUGIN in its source).";
		}

		void Need(bool fine, const char* what)
		{
			if (!fine)
			{
				throw std::invalid_argument(what);
			}
		}

	} // namespace

	// One loaded plugin: what it is given, and all it has added.
	class Plugins::Entry::Host final : public PluginHost
	{

	  public:

		Host(Editor& editor, Plugins& plugins, Entry& entry) : editor(editor), plugins(plugins), entry(entry) {}

		~Host() override
		{
			editor.animation.FigureLost();

			for (const auto& stage : animationStages)
			{
				try
				{
					stage.Clear(editor.scene);
				}
				catch (const std::exception& error)
				{
					spdlog::error("[Plugins] {} ended with an error: {}", entry.Manifest.Label, error.what());
				}
			}

			for (const auto& exit : exits)
			{
				try
				{
					exit();
				}
				catch (const std::exception& error)
				{
					spdlog::error("[Plugins] {} ended with an error: {}", entry.Manifest.Label, error.what());
				}
				catch (...)
				{
					spdlog::error("[Plugins] {} ended with an error.", entry.Manifest.Label);
				}
			}

			for (const std::string& command : commands)
			{
				editor.engine.GetCommandRegistry()->Unregister(command);
			}

			if (editor.agentServer)
			{
				for (const auto& tool : agentTools)
				{
					editor.agentServer->Unregister(tool.Name);
				}
			}
		}

		void AddPanel(PluginPanel panel) override
		{
			Need(!panel.Name.empty() && panel.Draw, "AddPanel: a name and Draw are needed.");
			Need(std::find(std::begin(OwnPanels), std::end(OwnPanels), panel.Name) == std::end(OwnPanels) && !plugins.FindPanel(panel.Name),
				("AddPanel: there is a panel \"" + panel.Name + "\" already.").c_str());

			// So that the layout keeps its place for the next start.
			auto& known = editor.settings.PluginPanels;

			if (std::find(known.begin(), known.end(), panel.Name) == known.end())
			{
				known.push_back(panel.Name);
			}

			panels.push_back(std::move(panel));
		}

		void AddMenuItem(PluginMenuItem item) override
		{
			Need(!item.Menu.empty() && !item.Label.empty() && item.Action, "AddMenuItem: a menu, a label and an Action are needed.");
			menuItems.push_back(std::move(item));
		}

		void AddTool(PluginTool added) override
		{
			Need(!added.Name.empty() && added.Use, "AddTool: a name and Use are needed.");
			Need(!plugins.FindTool(added.Name).second, "AddTool: there is a tool of that name already.");
			tools.push_back(std::move(added));
		}

		void AddOverlay(std::function<void(Engine::SceneOverlay&)> draw) override { overlays.push_back(std::move(draw)); }

		void AddInspector(PluginInspector inspector) override
		{
			Need(!inspector.Type.empty() && inspector.Draw, "AddInspector: a type and Draw are needed.");
			inspectors.push_back(std::move(inspector));
		}

		void AddAssetKind(PluginAssetKind kind) override
		{
			Need(kind.Extension.starts_with('.') && kind.Extension.size() > 1, "AddAssetKind: an extension with its dot is needed.");
			assetKinds.push_back(std::move(kind));
		}

		void AddImporter(PluginImporter importer) override
		{
			Need(!importer.Extensions.empty() && importer.Import, "AddImporter: extensions and Import are needed.");
			importers.push_back(std::move(importer));
		}

		void AddExportStep(PluginExportStep step) override
		{
			Need(static_cast<bool>(step.Run), "AddExportStep: Run is needed.");
			exportSteps.push_back(std::move(step));
		}

		void AddCommand(PluginCommand command) override
		{
			Need(!command.Name.empty() && command.Run, "AddCommand: a name and Run are needed.");
			auto& registry = *editor.engine.GetCommandRegistry();

			Need(!registry.Contains(command.Name), ("AddCommand: there is a command \"" + command.Name + "\" already.").c_str());

			registry.Register({ command.Name, command.Description, entry.Manifest.Label, command.Usage }, std::move(command.Run));
			commands.push_back(command.Name);
		}

		void AddAgentTool(Swim::Tooling::ToolDesc tool) override
		{
			Need(!tool.Name.empty() && (tool.Handler || tool.AsyncHandler), "AddAgentTool: a name and a handler are needed.");

			if (editor.agentServer)
			{
				const auto names = editor.agentServer->ListTools();
				Need(std::find(names.begin(), names.end(), tool.Name) == names.end(), ("AddAgentTool: there is a tool \"" + tool.Name + "\" already.").c_str());
				editor.agentServer->Register(tool);
			}

			agentTools.push_back(std::move(tool));
		}

		void AddFrame(std::function<void(double)> frame) override { frames.push_back(std::move(frame)); }

		void AddExit(std::function<void()> exit) override { exits.push_back(std::move(exit)); }

		const Engine::Project& GetProject() const override { return *editor.project; }

		EditSession& GetSession() override { return editor.session; }

		const Engine::TypeRegistry& GetTypes() const override { return editor.types; }

		Engine::SwimEngine& GetEngine() override { return editor.engine; }

		const std::string& GetScenePath() const override { return editor.scenePath; }

		bool IsPlaying() const override { return editor.playing; }

		const std::vector<std::uint64_t>& GetSelection() const override { return editor.selection; }

		void Select(std::vector<std::uint64_t> ids) override
		{
			std::erase_if(ids,
				[this](std::uint64_t id)
				{
					return !editor.session.GetDocument().Find(id);
				});
			editor.Select(std::move(ids));
		}

		void ShowPanel(const std::string& name) override
		{
			editor.Defer(
				[&editor = editor, name]
				{
					if (editor.plugins.FindPanel(name) || std::find(std::begin(OwnPanels), std::end(OwnPanels), name) != std::end(OwnPanels))
					{
						editor.ShowPanel(name);
					}
				});
		}

		void ChooseTool(const std::string& name) override { plugins.ChooseTool(name); }

		void OpenScene(const std::string& path) override
		{
			editor.Defer(
				[&editor = editor, path]
				{
					if (!editor.project)
					{
						return;
					}

					editor.WhenSaved(
						[&editor, path]
						{
							editor.OpenScene(path);
						});
				});
		}

		void OpenSource(const std::string& file, int line) override { editor.OpenSource({ file, line, 0 }); }

		void FilesChanged() override
		{
			editor.Defer(
				[&editor = editor]
				{
					if (editor.project)
					{
						editor.ScanAssets();
					}
				});
		}

		void Say(const std::string& text, bool error) override { editor.Say(text, error ? LogLevel::Error : LogLevel::Info); }

		void Later(std::function<void()> action) override { later.push_back(std::move(action)); }

		std::filesystem::path GetFolder() const override { return entry.Manifest.Folder; }

		void AddAnimationStage(PluginAnimationStage stage) override
		{
			Need(!stage.Folder.empty() && stage.Show && stage.Clear && stage.GetJoints && !stage.Characters.empty(),
				"AddAnimationStage: a folder, a character, Show, Clear and GetJoints are needed.");
			animationStages.push_back(std::move(stage));
		}

		Editor& editor;
		Plugins& plugins;
		Entry& entry;
		std::string failure; // Its code threw: it goes with the next frame.
		std::list<PluginPanel> panels;
		std::list<PluginMenuItem> menuItems;
		std::list<PluginTool> tools;
		std::list<std::function<void(Engine::SceneOverlay&)>> overlays;
		std::list<PluginInspector> inspectors;
		std::list<PluginAssetKind> assetKinds;
		std::list<PluginImporter> importers;
		std::list<PluginExportStep> exportSteps;
		std::list<PluginAnimationStage> animationStages;
		std::list<Swim::Tooling::ToolDesc> agentTools;
		std::list<std::function<void(double)>> frames;
		std::list<std::function<void()>> exits;
		std::vector<std::function<void()>> later;
		std::vector<std::string> commands;

	};

	Plugins::Entry::Entry() = default;

	Plugins::Entry::~Entry() = default;

	Plugins::Plugins(Editor& editor) : editor(editor) {}

	Plugins::~Plugins() = default;

	template <typename Action> bool Plugins::Run(Host& host, const char* doing, Action action, Gui* gui)
	{
		if (!host.failure.empty())
		{
			return false;
		}

		const Gui::Mark mark = gui ? gui->GetMark() : Gui::Mark();
		const bool editing = editor.session.IsEditing();
		std::string what;

		try
		{
			action();
			return true;
		}
		catch (const std::exception& error)
		{
			what = error.what();
		}
		catch (...)
		{
			what = "something that is no std::exception";
		}

		// As if it had not been asked: what it left open is closed, half a change is taken back.
		if (gui)
		{
			gui->Return(mark);
		}

		if (!editing)
		{
			while (editor.session.IsEditing())
			{
				editor.session.Cancel();
			}
		}

		host.failure = std::string("It was switched off: ") + doing + " threw \"" + what + "\".";
		return false;
	}

	// --- Which there are

	void Plugins::Scan(const std::filesystem::path& folder, bool ofProject)
	{
		std::error_code code;
		std::vector<std::filesystem::path> folders;

		for (std::filesystem::directory_iterator it(folder, code), end; !code && it != end; it.increment(code))
		{
			if (it->is_directory() && std::filesystem::exists(it->path() / PathFromUtf8(PathToUtf8(it->path().filename()) + ".swimplugin")))
			{
				folders.push_back(it->path());
			}
		}

		std::sort(folders.begin(), folders.end());

		for (const auto& found : folders)
		{
			std::string error;
			auto manifest = ReadPluginManifest(found, &error);
			const std::string name = PathToUtf8(found.filename());

			if (Entry* known = Find(name))
			{
				if (known->Manifest.Folder == found)
				{
					if (manifest)
					{
						known->Manifest = std::move(*manifest);
					}
				}
				else
				{
					spdlog::warn("[Plugins] {} is not used: there is another plugin of that name.", PathToUtf8(found));
				}

				continue;
			}

			auto entry = std::make_unique<Entry>();
			entry->OfProject = ofProject;

			if (manifest)
			{
				entry->Manifest = std::move(*manifest);
				SwimHost::RemoveOldCopies(found / ".swim" / "Loaded");
			}
			else
			{
				entry->Manifest.Name = entry->Manifest.Label = name;
				entry->Manifest.Folder = found;
				entry->Now = State::Failed;
				entry->Problem = error;
				entry->broken = true;
			}

			entries.push_back(std::move(entry));
		}
	}

	void Plugins::ProjectOpened()
	{
		Scan(editor.project->GetFolder() / "Plugins", true);
		Scan(GetSharedFolder(), false);
		looked = now;
	}

	void Plugins::ProjectClosing()
	{
		build.Cancel();
		tool.clear();

		for (const auto& entry : entries)
		{
			entry->live.reset();
		}

		entries.clear();
	}

	std::filesystem::path Plugins::GetSharedFolder()
	{
		return PathFromUtf8(SWIM_EDITOR_PLUGINS);
	}

	Plugins::Entry* Plugins::Find(std::string_view name) const
	{
		const auto found = std::find_if(entries.begin(), entries.end(),
			[&](const auto& entry)
			{
				return entry->Manifest.Name == name;
			});
		return found == entries.end() ? nullptr : found->get();
	}

	std::string Plugins::GetKey(const Entry& entry) const
	{
		return entry.OfProject ? PathToUtf8(entry.Manifest.Folder) : entry.Manifest.Name;
	}

	bool Plugins::IsWanted(const Entry& entry) const
	{
		if (entry.OfProject && editor.codeOff)
		{
			return false;
		}

		// Those of the project belong to it; the others are offered.
		const auto chosen = editor.settings.PluginSwitches.find(GetKey(entry));
		return chosen != editor.settings.PluginSwitches.end() ? chosen->second : entry.OfProject;
	}

	void Plugins::Switch(const std::string& name, bool on)
	{
		Entry* entry = Find(name);

		if (!entry || entry->broken)
		{
			return;
		}

		editor.settings.PluginSwitches[GetKey(*entry)] = on;
		editor.SaveSettings();

		if (on && entry->Now == State::Failed)
		{
			entry->Now = State::Off; // Tried again.
		}
	}

	void Plugins::Reload(const std::string& name)
	{
		// Its manifest may be new as well.
		if (Entry* entry = Find(name); entry && entry->broken)
		{
			std::erase_if(entries,
				[&](const auto& other)
				{
					return other.get() == entry;
				});
			ProjectOpened();
		}

		if (Entry* entry = Find(name); entry && !entry->broken && IsWanted(*entry) && entry->Now != State::Building)
		{
			entry->Now = State::Waiting;
			entry->build = true;
			entry->Problem.clear();
		}
	}

	void Plugins::GameBuilt()
	{
		for (const auto& entry : entries)
		{
			if (!entry->Manifest.NeedsGame.empty() && entry->Now != State::Off && !entry->broken)
			{
				Reload(entry->Manifest.Name);
			}
		}
	}

	bool Plugins::IsBusy() const
	{
		return std::any_of(entries.begin(), entries.end(),
			[this](const auto& entry)
			{
				return entry->Now == State::Waiting || entry->Now == State::Building || (entry->Now == State::Off && IsWanted(*entry));
			});
	}

	bool Plugins::Create(const std::string& name, bool ofProject, std::string& error)
	{
		if (!Engine::IsCodeName(name))
		{
			error = "The name is also one in C++: letters, digits and _, and no digit first.";
			return false;
		}

		if (Find(name) || editor.types.Find(name) || name == editor.project->Module)
		{
			error = "That name is taken.";
			return false;
		}

		if (ofProject && editor.codeOff)
		{
			error = "The code of this project is off.";
			return false;
		}

		const auto folder = (ofProject ? editor.project->GetFolder() / "Plugins" : GetSharedFolder()) / PathFromUtf8(name);

		if (!WriteStarterPlugin(folder, name, &error))
		{
			return false;
		}

		ProjectOpened();
		Switch(name, true);
		return true;
	}

	// --- Building and loading

	std::filesystem::path Plugins::GetLibrary(const Entry& entry) const
	{
		return entry.Manifest.Folder / ".swim" / "Binaries" / SwimHost::GetModuleFileName(entry.Manifest.Name);
	}

	void Plugins::Unload(Entry& entry)
	{
		if (!entry.live)
		{
			return;
		}

		if (std::any_of(entry.live->tools.begin(), entry.live->tools.end(),
				[this](const PluginTool& other)
				{
					return other.Name == tool;
				}))
		{
			tool.clear();
		}

		entry.live.reset();
	}

	bool Plugins::Load(Entry& entry)
	{
		std::error_code code;
		const auto file = GetLibrary(entry);
		entry.loaded = entry.seen = std::filesystem::last_write_time(file, code);
		std::string problem;
		const auto* library = SwimHost::LoadModule(
			file, entry.Manifest.Folder / ".swim" / "Loaded",
			[&](const Engine::SwimModuleInfo* info)
			{
				return CheckPlugin(info, entry.Manifest.Name);
			},
			problem);

		if (!library)
		{
			entry.Problem = problem;
			return false;
		}

		Unload(entry); // Before the new one adds the same again.
		entry.live = std::make_unique<Host>(editor, *this, entry);
		const auto start = reinterpret_cast<PluginRegister>(library->GetFunction("SwimModuleRegister"));

		if (Run(*entry.live, "SWIM_PLUGIN",
				[&]
				{
					start(entry.live.get());
				}))
		{
			entry.Now = State::On;
			entry.Problem.clear();
			spdlog::info("[Plugins] {} {} is on.", entry.Manifest.Label, entry.Manifest.Version);
		}

		return true; // It was loaded; when it threw, Update sees to it.
	}

	void Plugins::Update(double seconds)
	{
		now += seconds;

		for (GameBuild::Line& line : build.TakeLines())
		{
			spdlog::default_logger()->log(line.Kind == OutputKind::Error ? spdlog::level::err
					: line.Kind == OutputKind::Warning					 ? spdlog::level::warn
																		 : spdlog::level::info,
				line.Text);
		}

		if (const auto result = build.TakeResult())
		{
			Entry* entry = Find(std::exchange(building, {}));

			if (entry && entry->Now == State::Building)
			{
				if (result->Ok && Load(*entry))
				{
				}
				else
				{
					if (!result->Ok)
					{
						entry->Problem = result->Cancelled ? std::string("Its build was cancelled.")
							: !result->Problem.empty()	   ? "It could not be built: " + result->Problem
														   : "It could not be built: " + std::to_string(result->Errors) + (result->Errors == 1 ? " error" : " errors") + ", see the console.";
					}

					entry->Now = entry->live ? State::On : State::Failed;
					editor.Say("The plugin " + entry->Manifest.Label + ": " + entry->Problem + (entry->live ? " The one from before is still in use." : ""), LogLevel::Error);
				}
			}
		}

		if (!editor.project)
		{
			return;
		}

		const bool look = now - looked > 1.0;
		looked = look ? now : looked;

		for (const auto& item : entries)
		{
			Entry& entry = *item;

			if (entry.live && !entry.live->failure.empty())
			{
				entry.Problem = entry.live->failure;
				Unload(entry);
				entry.Now = State::Failed;
				editor.Say("The plugin " + entry.Manifest.Label + ": " + entry.Problem, LogLevel::Error);
			}

			if (entry.live)
			{
				for (const auto& frame : entry.live->frames)
				{
					Run(*entry.live, "its work of a frame",
						[&]
						{
							frame(seconds);
						});
				}

				for (const auto& action : std::exchange(entry.live->later, {}))
				{
					Run(*entry.live, "something it did later", action);
				}
			}

			if (entry.broken)
			{
				continue;
			}

			if (!IsWanted(entry))
			{
				if (entry.Now != State::Off)
				{
					if (building == entry.Manifest.Name)
					{
						build.Cancel();
					}

					Unload(entry);
					entry.Now = State::Off;
					entry.Problem.clear();
				}

				continue;
			}

			std::error_code code;

			if (entry.Now == State::Off)
			{
				entry.Now = State::Waiting;
				entry.build = !std::filesystem::exists(GetLibrary(entry), code);
			}

			// Somebody built it outside (Visual Studio): taken once it no longer changes.
			if (look && (entry.Now == State::On || entry.Now == State::Failed))
			{
				const auto time = std::filesystem::last_write_time(GetLibrary(entry), code);

				if (!code && time != entry.loaded && time == entry.seen)
				{
					entry.Now = State::Waiting;
					entry.build = false;
				}

				entry.seen = code ? entry.seen : time;
			}

			if (entry.Now != State::Waiting)
			{
				continue;
			}

			if (!entry.Manifest.NeedsGame.empty() && entry.Manifest.NeedsGame != editor.project->Module)
			{
				entry.Now = State::Failed;
				entry.Problem = "It needs the game " + entry.Manifest.NeedsGame + ", which this project does not have.";
				continue;
			}

			if (!entry.build && Load(entry))
			{
				continue;
			}

			// Never built here, or for another editor.
			entry.build = true;

			if (build.IsRunning() || (editor.build.IsRunning() && !entry.Manifest.NeedsGame.empty()))
			{
				continue;
			}

			const auto sdk = FindGameSdk(editor.engine.GetPlatformSystem().GetFileSystem().GetExecutableDirectory());
			const auto folder = entry.Manifest.NeedsGame.empty() ? entry.Manifest.Folder : editor.project->GetFolder();
			WriteEnginePlace(folder, sdk);
			std::cout << "[Build] Plugin " << entry.Manifest.Name << " ...\n";
			entry.build = false;
			entry.Now = State::Building;
			building = entry.Manifest.Name;
			build.Start(folder, building, sdk);
		}
	}

	// --- What they add

	std::vector<const PluginPanel*> Plugins::GetPanels() const
	{
		std::vector<const PluginPanel*> panels;

		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const PluginPanel& panel : entry->live->panels)
				{
					panels.push_back(&panel);
				}
			}
		}

		return panels;
	}

	const PluginPanel* Plugins::FindPanel(std::string_view name) const
	{
		for (const PluginPanel* panel : GetPanels())
		{
			if (panel->Name == name)
			{
				return panel;
			}
		}

		return nullptr;
	}

	void Plugins::DrawPanel(const std::string& name, Gui& gui, const Rect& area)
	{
		for (const auto& entry : entries)
		{
			if (!entry->live)
			{
				continue;
			}

			for (const PluginPanel& panel : entry->live->panels)
			{
				if (panel.Name == name)
				{
					Run(
						*entry->live, "its panel",
						[&]
						{
							panel.Draw(gui, area);
						},
						&gui);
					return;
				}
			}
		}

		// Its place is kept: the plugin is being built, or is off for now.
		gui.TextBlock("This panel belongs to a plugin that is not on. Window > Plugins shows them.", area.Inset(12, 10), Style::TextFaint);
	}

	std::vector<std::string> Plugins::GetMenus() const
	{
		std::vector<std::string> menus;

		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const PluginMenuItem& item : entry->live->menuItems)
				{
					if (std::find(menus.begin(), menus.end(), item.Menu) == menus.end())
					{
						menus.push_back(item.Menu);
					}
				}
			}
		}

		return menus;
	}

	std::string Plugins::GetKeys(const PluginMenuItem& item)
	{
		if (item.Key == Swim::Platform::KeyCode::Unknown)
		{
			return {};
		}

		// The two lists of keys agree but for the two Super keys, which only the layout's has.
		const int number = static_cast<int>(item.Key);
		Swim::Input::InputBinding binding;
		binding.Type = Swim::Input::InputBindingType::ScanCode;
		binding.PhysicalKey = static_cast<Swim::Platform::ScanCode>(number >= static_cast<int>(Swim::Platform::KeyCode::Up) ? number - 2 : number);
		return (item.Control ? "Ctrl+" : "") + std::string(item.Shift ? "Shift+" : "") + Swim::Input::FormatBinding(binding);
	}

	void Plugins::AddMenuItems(const std::string& menu, std::vector<Gui::MenuItem>& items)
	{
		bool first = !items.empty();

		for (const auto& entry : entries)
		{
			if (!entry->live)
			{
				continue;
			}

			Host& host = *entry->live;

			for (const PluginMenuItem& item : host.menuItems)
			{
				if (item.Menu != menu)
				{
					continue;
				}

				if (std::exchange(first, false))
				{
					items.push_back({});
				}

				bool enabled = true;
				bool checked = false;
				Run(host, "a menu entry",
					[&]
					{
						enabled = !item.Enabled || item.Enabled();
						checked = item.Checked && item.Checked();
					});
				items.push_back({ .Label = item.Label, .Keys = GetKeys(item), .Enabled = enabled, .Checked = checked, .Symbol = item.Symbol,
					.Action =
						[&host, action = item.Action]
					{
						host.later.push_back(action);
					} });
			}
		}
	}

	void Plugins::Shortcuts(Gui& gui)
	{
		for (const auto& entry : entries)
		{
			if (!entry->live)
			{
				continue;
			}

			Host& host = *entry->live;

			for (const PluginMenuItem& item : host.menuItems)
			{
				if (item.Key == Swim::Platform::KeyCode::Unknown || !gui.Shortcut(item.Key, item.Control, item.Shift))
				{
					continue;
				}

				Run(host, "a menu entry",
					[&]
					{
						if (!item.Enabled || item.Enabled())
						{
							host.later.push_back(item.Action);
						}
					});
			}
		}
	}

	std::vector<const PluginTool*> Plugins::GetTools() const
	{
		std::vector<const PluginTool*> tools;

		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const PluginTool& other : entry->live->tools)
				{
					tools.push_back(&other);
				}
			}
		}

		return tools;
	}

	std::pair<Plugins::Host*, const PluginTool*> Plugins::FindTool(std::string_view name) const
	{
		for (const auto& entry : entries)
		{
			if (entry->live && !name.empty())
			{
				for (const PluginTool& other : entry->live->tools)
				{
					if (other.Name == name)
					{
						return { entry->live.get(), &other };
					}
				}
			}
		}

		return {};
	}

	bool Plugins::UseTool(Gui& gui, const ScenePointer& pointer)
	{
		const auto [host, chosen] = FindTool(tool);
		bool used = false;

		if (chosen)
		{
			Run(
				*host, "its tool",
				[&, &chosen = chosen]
				{
					used = chosen->Use(gui, pointer);
				},
				&gui);
		}

		return used;
	}

	void Plugins::DrawOverlays(Engine::SceneOverlay& overlay)
	{
		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const auto& draw : entry->live->overlays)
				{
					Run(*entry->live, "what it draws in the scene",
						[&]
						{
							draw(overlay);
						});
				}
			}
		}

		if (const auto [host, chosen] = FindTool(tool); chosen && chosen->Draw)
		{
			Run(*host, "what its tool draws",
				[&, &chosen = chosen]
				{
					chosen->Draw(overlay);
				});
		}
	}

	void Plugins::Inspect(const std::string& type, Gui& gui, Rect& area, const std::vector<std::uint64_t>& ids)
	{
		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const PluginInspector& inspector : entry->live->inspectors)
				{
					if (inspector.Type == type)
					{
						Run(
							*entry->live, "its part of the inspector",
							[&]
							{
								inspector.Draw(gui, area, ids);
							},
							&gui);
					}
				}
			}
		}
	}

	std::vector<const PluginAssetKind*> Plugins::GetAssetKinds() const
	{
		std::vector<const PluginAssetKind*> kinds;

		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const PluginAssetKind& kind : entry->live->assetKinds)
				{
					kinds.push_back(&kind);
				}
			}
		}

		return kinds;
	}

	std::pair<Plugins::Host*, const PluginAssetKind*> Plugins::FindKind(std::string_view extension) const
	{
		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const PluginAssetKind& kind : entry->live->assetKinds)
				{
					if (kind.Extension == extension)
					{
						return { entry->live.get(), &kind };
					}
				}
			}
		}

		return {};
	}

	std::pair<Plugins::Host*, const PluginAnimationStage*> Plugins::FindStage(std::string_view clip) const
	{
		std::pair<Host*, const PluginAnimationStage*> best{};

		for (const auto& entry : entries)
		{
			if (entry->live && entry->live->failure.empty())
			{
				for (const PluginAnimationStage& stage : entry->live->animationStages)
				{
					if (clip.starts_with(stage.Folder + "/") && (!best.second || stage.Folder.size() > best.second->Folder.size()))
					{
						best = { entry->live.get(), &stage };
					}
				}
			}
		}

		return best;
	}

	const PluginAnimationStage* Plugins::FindAnimationStage(std::string_view clip) const { return FindStage(clip).second; }

	bool Plugins::UseAnimationStage(std::string_view clip, const std::function<void(const PluginAnimationStage&)>& use)
	{
		const auto [host, stage] = FindStage(clip);
		return stage && Run(*host, "what it shows a clip with", [&, &stage = stage] { use(*stage); });
	}

	bool Plugins::InspectAsset(const std::string& path, std::string_view extension, Gui& gui, Rect& area)
	{
		const auto [host, kind] = FindKind(extension);
		return kind && kind->Inspect &&
			Run(
				*host, "its part of the inspector",
				[&, &kind = kind]
				{
					kind->Inspect(gui, area, path);
				},
				&gui);
	}

	bool Plugins::OpenAsset(const std::string& path, std::string_view extension)
	{
		const auto [host, kind] = FindKind(extension);

		if (!kind || !kind->Open)
		{
			return false;
		}

		Run(*host, "opening a file",
			[&, &kind = kind]
			{
				kind->Open(path);
			});
		return true;
	}

	std::string Plugins::MakeAsset(std::string_view extension)
	{
		const auto [host, kind] = FindKind(extension);
		std::string text;

		if (kind && kind->Create)
		{
			Run(*host, "making a file",
				[&, &kind = kind]
				{
					text = kind->Create();
				});
		}

		return text;
	}

	std::optional<std::filesystem::path> Plugins::Import(const std::filesystem::path& file, const std::filesystem::path& folder, std::string& error)
	{
		std::string extension = PathToUtf8(file.extension());
		std::transform(extension.begin(), extension.end(), extension.begin(),
			[](char c)
			{
				return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
			});

		for (const auto& entry : entries)
		{
			if (!entry->live)
			{
				continue;
			}

			for (const PluginImporter& importer : entry->live->importers)
			{
				if (std::find(importer.Extensions.begin(), importer.Extensions.end(), extension) == importer.Extensions.end())
				{
					continue;
				}

				// A file that is not right is the file's fault: the plugin stays on.
				try
				{
					return importer.Import(file, folder);
				}
				catch (const std::exception& problem)
				{
					error = problem.what();
				}

				return std::filesystem::path();
			}
		}

		return std::nullopt;
	}

	void Plugins::Export(PluginExport& made)
	{
		for (const auto& entry : entries)
		{
			if (!entry->live)
			{
				continue;
			}

			for (const PluginExportStep& step : entry->live->exportSteps)
			{
				try
				{
					step.Run(made);
				}
				catch (const std::exception& error)
				{
					throw std::runtime_error(entry->Manifest.Label + (step.Name.empty() ? "" : " (" + step.Name + ")") + ": " + error.what());
				}
			}
		}
	}

	std::vector<const Swim::Tooling::ToolDesc*> Plugins::GetAgentTools() const
	{
		std::vector<const Swim::Tooling::ToolDesc*> tools;

		for (const auto& entry : entries)
		{
			if (entry->live)
			{
				for (const auto& other : entry->live->agentTools)
				{
					tools.push_back(&other);
				}
			}
		}

		return tools;
	}

	void Plugins::RegisterTools(Swim::Tooling::ToolServer& server)
	{
		for (const auto* other : GetAgentTools())
		{
			server.Register(*other);
		}
	}

} // namespace SwimEditor
