#include "Editor/App/Editor.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <cmath>
#include <ctime>

// Everything around the panels: bars, docking, dialogs and the launcher.
namespace SwimEditor
{

	using Swim::Platform::CursorShape;
	using Swim::Platform::KeyCode;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		constexpr float TabHeight = 26.0f;
		constexpr float SplitterWidth = 4.0f;

		Icon PanelIcon(std::string_view panel)
		{
			constexpr std::pair<const char*, Icon> icons[] = { { "Entities", Icon::Entity }, { "Scene", Icon::Scene }, { "Inspector", Icon::Inspector },
				{ "Assets", Icon::Folder }, { "Console", Icon::Console }, { "History", Icon::History },
				{ "Plugins", Icon::Build }, { "Animation", Icon::Wave } };

			for (const auto& [name, icon] : icons)
			{
				if (panel == name)
				{
					return icon;
				}
			}

			return Icon::None;
		}

		std::string ShowDate(std::int64_t secondsSince1970)
		{
			const std::time_t time = static_cast<std::time_t>(secondsSince1970);
			std::tm local{};
#if defined(_WIN32)
			localtime_s(&local, &time);
#else
			localtime_r(&time, &local);
#endif
			char text[40];
			std::strftime(text, sizeof(text), "%Y-%m-%d  %H:%M", &local);
			return text;
		}

		constexpr std::pair<const char*, const char*> ShortcutList[] = {
			{ "Fly the camera", "Hold right mouse, WASD, Q/E; Shift faster, Ctrl fastest" },
			{ "Fly speed", "Wheel while flying" },
			{ "Turn around the focus", "Alt + left mouse" },
			{ "Slide the view", "Middle mouse" },
			{ "Closer, farther", "Wheel" },
			{ "Look at the selection", "F" },
			{ "Select, move, rotate, scale", "Q, W, E, R" },
			{ "World or own axes", "X" },
			{ "Snap while dragging a handle", "Hold Ctrl" },
			{ "Grid", "G" },
			{ "Add to the selection", "Ctrl or Shift + click" },
			{ "Play, stop", "Ctrl+P" },
			{ "Build the game's C++", "Ctrl+B" },
			{ "Pause", "Ctrl+Shift+P" },
			{ "One step", "F10" },
			{ "Keyboard and mouse back from the game", "Shift+Escape" },
			{ "Picture over the whole screen, and back", "F11" },
			{ "Picture over the whole window, and back", "Shift+F11" },
			{ "Undo, redo", "Ctrl+Z, Ctrl+Y" },
			{ "Save, save as", "Ctrl+S, Ctrl+Shift+S" },
			{ "New scene, open scene", "Ctrl+N, Ctrl+O" },
			{ "Copy, cut, paste, duplicate", "Ctrl+C, X, V, D" },
			{ "Rename, delete", "F2, Delete" },
			{ "Finer, coarser while dragging a number", "Alt, Shift" },
		};

	} // namespace

	// --- Bars -------------------------------------------------------------------------

	void Editor::MenuBar(Rect bar)
	{
		gui.Fill(bar, Style::Bar);
		gui.DrawIcon(Icon::Wave, bar.CutLeft(30), Style::Accent);
		gui.PushId("Menu");
		using Items = std::vector<Gui::MenuItem>;
		const auto later = [this](auto action)
		{
			return std::function<void()>(
				[this, action]
				{
					Defer(action);
				});
		};
		const bool edits = !playing;
		const bool some = !selection.empty();
		auto& layout = settings.Layout;

		const auto fileMenu = [&]() -> Items
		{
			return {
				{ .Label = "New Scene", .Keys = "Ctrl+N", .Symbol = Icon::Scene, .Action = later([this] { WhenSaved([this] { OpenScene(""); }); }) },
				{ .Label = "Open Scene...", .Keys = "Ctrl+O", .Action = later([this] { ShowDialog(Dialog::OpenScene); }) },
				{},
				{ .Label = "Save", .Keys = "Ctrl+S", .Symbol = Icon::Save, .Action = later([this] { Save(); }) },
				{ .Label = "Save As...", .Keys = "Ctrl+Shift+S", .Action = later([this] { ShowDialog(Dialog::SaveAs); }) },
				{},
				{ .Label = "Export Game...", .Symbol = Icon::Build, .Action = later([this] { ShowDialog(Dialog::Export); }) },
				{ .Label = "Project Settings...", .Symbol = Icon::Settings, .Action = later([this] { ShowDialog(Dialog::ProjectSettings); }) },
				{ .Label = "Close Project", .Action = later([this] { AskToClose(); }) },
				{},
				{ .Label = "Quit", .Action = later([this] { AskToQuit(); }) },
			};
		};
		const auto editMenu = [&]() -> Items
		{
			const auto& history = session.GetHistory();
			const std::size_t position = session.GetPosition();
			return {
				{ .Label = position > 0 ? "Undo " + history[position - 1].Label : std::string("Undo"), .Keys = "Ctrl+Z", .Enabled = edits && session.CanUndo(),
					.Symbol = Icon::Undo, .Action = later([this] { session.Undo(); }) },
				{ .Label = position < history.size() ? "Redo " + history[position].Label : std::string("Redo"), .Keys = "Ctrl+Y",
					.Enabled = edits && session.CanRedo(), .Symbol = Icon::Redo, .Action = later([this] { session.Redo(); }) },
				{},
				{ .Label = "Cut", .Keys = "Ctrl+X", .Enabled = edits && some, .Action = later([this] { CopySelection(true); }) },
				{ .Label = "Copy", .Keys = "Ctrl+C", .Enabled = some, .Action = later([this] { CopySelection(false); }) },
				{ .Label = "Paste", .Keys = "Ctrl+V", .Enabled = edits, .Action = later([this] { PasteClipboard(); }) },
				{ .Label = "Duplicate", .Keys = "Ctrl+D", .Enabled = edits && some, .Action = later([this] { DuplicateSelection(); }) },
				{ .Label = "Delete", .Keys = "Del", .Enabled = edits && some, .Symbol = Icon::Trash,
					.Action = later(
						[this]
						{
							activePanel = "Entities";
							DeleteSelection();
						}) },
				{},
				{ .Label = "Put on Ground", .Keys = "End", .Enabled = edits && some, .Symbol = Icon::Ground, .Action = later([this] { PutOnGround(); }) },
				{ .Label = "Select All", .Keys = "Ctrl+A", .Action = later([this] { SelectAll(); }) },
			};
		};
		const auto playMenu = [&]() -> Items
		{
			const bool paused = engine.IsFrozen();
			return {
				{ .Label = playing ? "Stop" : "Play", .Keys = "Ctrl+P", .Symbol = playing ? Icon::Stop : Icon::Play,
					.Action = later([this] { playing ? Stop() : Play(); }) },
				{ .Label = paused ? "Resume" : "Pause", .Keys = "Ctrl+Shift+P", .Enabled = playing, .Symbol = Icon::Pause, .Action = later([this] { Pause(); }) },
				{ .Label = "Step", .Keys = "F10", .Enabled = playing, .Symbol = Icon::Step, .Action = later([this] { Step(); }) },
				{},
				{ .Label = "Start as It Is", .Checked = settings.PlayView == ViewMode::Normal, .Action = [this] { SetPlayView(ViewMode::Normal); } },
				{ .Label = "Start Maximized", .Checked = settings.PlayView == ViewMode::Maximized, .Action = [this] { SetPlayView(ViewMode::Maximized); } },
				{ .Label = "Start in Full Screen", .Checked = settings.PlayView == ViewMode::FullScreen, .Action = [this] { SetPlayView(ViewMode::FullScreen); } },
			};
		};
		const auto buildMenu = [&]() -> Items
		{
			const bool code = !project->Module.empty();
			return {
				{ .Label = "Build Game Code", .Keys = "Ctrl+B", .Enabled = code && !build.IsRunning(), .Symbol = Icon::Build, .Action = later([this] { Build(); }) },
				{ .Label = "Make Assets", .Enabled = HasBaker() && !build.IsRunning(), .Symbol = Icon::Model, .Action = later([this] { MakeAssets(); }) },
				{ .Label = "Cancel Build", .Enabled = build.IsRunning(), .Action = later([this] { build.Cancel(); }) },
				{ .Label = "Forget Built Files and Build", .Enabled = code && !build.IsRunning(),
					.Action = later(
						[this]
						{
							Confirm("Build everything anew?", "All built files of this project are deleted first. The next build takes as long as the very first.", "Delete and Build",
								[this]
								{
									std::error_code ignored;
									std::filesystem::remove_all(project->GetPrivateFolder() / "Build", ignored);
									Build();
								});
						}) },
				{},
				{ .Label = "Add C++ Code", .Enabled = !code && !codeOff, .Symbol = Icon::Code, .Action = later([this] { AddGameCode(); }) },
				{ .Label = "New Plugin...", .Action = later([this] { ShowDialog(Dialog::NewPlugin); }) },
				{ .Label = "Trust This Project...", .Enabled = codeOff, .Action = later([this] { ShowDialog(Dialog::Trust); }) },
			};
		};
		const auto viewMenu = [&]() -> Items
		{
			return {
				{ .Label = "Grid", .Keys = "G", .Checked = settings.ShowGrid, .Action = [this] { settings.ShowGrid = !settings.ShowGrid; } },
				{ .Label = "Entity Icons", .Checked = settings.ShowIcons, .Action = [this] { settings.ShowIcons = !settings.ShowIcons; } },
				{ .Label = "Interfaces", .Checked = settings.ShowUi, .Action = [this] { settings.ShowUi = !settings.ShowUi; } },
				{ .Label = "World Axes", .Keys = "X", .Checked = worldAxes, .Action = [this] { worldAxes = !worldAxes; } },
				{ .Label = "Snap", .Checked = settings.SnapOn, .Action = [this] { settings.SnapOn = !settings.SnapOn; } },
				{ .Label = "Points Follow the Ground", .Checked = settings.SnapGround, .Action = [this] { settings.SnapGround = !settings.SnapGround; } },
				{},
				{ .Label = "Animate", .Enabled = edits, .Checked = animated, .Action = later([this] { SetAnimated(!animated); }) },
				{ .Label = "Normal Size", .Checked = modes.Get() == ViewMode::Normal, .Action = later([this] { SetViewMode(ViewMode::Normal); }) },
				{ .Label = "Maximized", .Keys = GetViewKeyName(ViewMode::Maximized), .Checked = modes.Get() == ViewMode::Maximized,
					.Action = later([this] { ToggleViewMode(ViewMode::Maximized); }) },
				{ .Label = "Full Screen", .Keys = GetViewKeyName(ViewMode::FullScreen), .Checked = modes.IsFull(),
					.Action = later([this] { ToggleViewMode(ViewMode::FullScreen); }) },
				{ .Label = "Look at Selection", .Keys = "F", .Enabled = some, .Action = later([this] { FrameSelection(); }) },
			};
		};
		const auto windowMenu = [&]() -> Items
		{
			Items items;

			std::vector<std::string> panels{ "Entities", "Inspector", "Assets", "Console", "History", "Plugins", "Animation" };

			for (const PluginPanel* panel : plugins.GetPanels())
			{
				panels.push_back(panel->Name);
			}

			for (const std::string& panel : panels)
			{
				const bool open = layout.IsOpen(panel);
				items.push_back({ .Label = panel, .Checked = open,
					.Action = later(
						[this, panel, open]
						{
							open ? settings.Layout.Close(panel) : ShowPanel(panel);
						}) });
			}

			items.push_back({});
			items.push_back({ .Label = "Reset Layout", .Symbol = Icon::Refresh, .Action = later(
								  [this]
								  {
									  Confirm("Reset the layout?", "All panels go back to where they were at first.", "Reset", [this] { settings.Layout = DockLayout::MakeDefault(); });
								  }) });
			return items;
		};
		const auto settingsMenu = [&]() -> Items
		{
			return {
				{ .Label = "Editor Settings...", .Symbol = Icon::Settings, .Action = later([this] { ShowDialog(Dialog::Preferences); }) },
				{ .Label = "Project Settings...", .Action = later([this] { ShowDialog(Dialog::ProjectSettings); }) },
				{ .Label = "Agent Access (MCP)...", .Checked = agentTransport.IsRunning(), .Symbol = Icon::Agent, .Action = later([this] { ShowDialog(Dialog::Agents); }) },
				{},
				{ .Label = "Keys and Mouse...", .Keys = "F1", .Action = later([this] { ShowDialog(Dialog::Shortcuts); }) },
			};
		};

		std::vector<std::pair<std::string, std::function<Items()>>> menus = { { "File", fileMenu }, { "Edit", editMenu },
			{ "Create", [this] { return MakeCreateMenu(0); } }, { "Play", playMenu }, { "Build", buildMenu }, { "View", viewMenu }, { "Window", windowMenu },
			{ "Settings", settingsMenu } };

		for (const std::string& menu : plugins.GetMenus())
		{
			if (std::none_of(menus.begin(), menus.end(), [&](const auto& known) { return known.first == menu; }))
			{
				menus.insert(menus.end() - 2, { menu, [] { return Items(); } }); // Before Window and Settings.
			}
		}

		bool anyOpen = false;

		for (const auto& [name, items] : menus)
		{
			anyOpen = anyOpen || gui.IsPopupOpen(name);
		}

		for (const auto& [name, items] : menus)
		{
			const Rect title = bar.CutLeft(gui.MeasureText(name) + 18.0f);
			const Interaction it = gui.Interact(name, title);
			const bool open = gui.IsPopupOpen(name);

			// With one open, passing over another title opens that one instead.
			if (it.Clicked || (anyOpen && !open && title.Contains(gui.GetMouse()) && dialog == Dialog::None))
			{
				gui.ClosePopups();
				gui.OpenPopup(name, title);
			}

			if (it.Hovered || open)
			{
				gui.Fill(title.Inset(0, 2), open ? Style::AccentDeep : Style::Hover, Style::Radius);
			}

			gui.Text(name, title, open ? Style::TextStrong : Style::Text, Align::Center);

			if (gui.IsPopupOpen(name))
			{
				Items shown = items();
				plugins.AddMenuItems(name, shown);
				gui.Menu(name, shown);
			}
		}

		gui.PopId();
		bar.CutRight(10);
		gui.Text(project->Name, bar, Style::TextDim, Align::Right);
	}

	void Editor::Toolbar(Rect bar)
	{
		gui.Fill(bar, Style::Bar);
		gui.Fill({ bar.X, bar.Bottom() - 1, bar.W, 1 }, Style::Border);
		gui.PushId("Toolbar");
		const Rect whole = bar;
		bar = bar.Inset(8, 5);
		const auto button = [&](const char* name, Icon icon, const char* tip, bool on, bool enabled, auto action)
		{
			if (gui.IconButton(name, icon, bar.CutLeft(28), tip, on, enabled))
			{
				Defer(action);
			}

			bar.CutLeft(2);
		};
		const auto gap = [&]
		{
			bar.CutLeft(5);
			gui.Fill(bar.CutLeft(1).Inset(0, 4), Style::BorderStrong);
			bar.CutLeft(7);
		};
		button("Save", Icon::Save, "Save (Ctrl+S)", false, session.IsDirty() || (scenePath.empty() && shownAsset.empty()), [this] { Save(); });
		button("Undo", Icon::Undo, "Undo (Ctrl+Z)", false, !playing && session.CanUndo(), [this] { session.Undo(); });
		button("Redo", Icon::Redo, "Redo (Ctrl+Y)", false, !playing && session.CanRedo(), [this] { session.Redo(); });
		gap();
		const bool handles = plugins.GetTool().empty();
		button("Select", Icon::Select, "Select (Q)", handles && tool == Tool::Select, true, [this] { ChooseTool(Tool::Select); });
		button("Move", Icon::Move, "Move (W)", handles && tool == Tool::Move, true, [this] { ChooseTool(Tool::Move); });
		button("Rotate", Icon::Rotate, "Rotate (E)", handles && tool == Tool::Rotate, true, [this] { ChooseTool(Tool::Rotate); });
		button("Scale", Icon::Scale, "Scale (R)", handles && tool == Tool::Scale, true, [this] { ChooseTool(Tool::Scale); });

		for (const PluginTool* other : plugins.GetTools())
		{
			button(other->Name.c_str(), other->Symbol, (other->Tooltip.empty() ? other->Name : other->Tooltip).c_str(), plugins.GetTool() == other->Name, !playing,
				[this, name = other->Name] { plugins.ChooseTool(plugins.GetTool() == name ? std::string() : name); });
		}

		gap();
		button("Axes", worldAxes ? Icon::World : Icon::Local, worldAxes ? "Along the world's axes (X)" : "Along the entity's own axes (X)", false, true,
			[this] { worldAxes = !worldAxes; });
		button("Snap", Icon::Snap, "Snap to steps (or hold Ctrl)", settings.SnapOn, true, [this] { settings.SnapOn = !settings.SnapOn; });
		button("Ground", Icon::Ground, "Points of a spline follow the ground while they are moved", settings.SnapGround, true,
			[this] { settings.SnapGround = !settings.SnapGround; });
		button("Grid", Icon::Grid, "Grid (G)", settings.ShowGrid, true, [this] { settings.ShowGrid = !settings.ShowGrid; });

		gap();

		if (build.IsRunning())
		{
			button("Cancel Build", Icon::Close, "Cancel the build", true, true, [this] { build.Cancel(); });
		}
		else
		{
			button("Build", Icon::Build, "Build the game's C++ and take it over (Ctrl+B)", false, !project->Module.empty(), [this] { Build(); });
		}

		// Play, pause, stop, step, in the middle of the window.
		const bool paused = engine.IsFrozen();
		const Rect middle = whole.Center(148, 28);
		gui.Box(middle, Style::Field, playing ? WithAlpha(Style::Accent, 0.8f) : Style::Border, 5.0f);
		bar = middle.Inset(3, 2);
		const auto control = [&](const char* name, Icon icon, const char* tip, bool on, bool enabled, const Color* tint, auto action)
		{
			if (gui.IconButton(name, icon, bar.CutLeft(34), tip, on, enabled, tint))
			{
				Defer(action);
			}

			bar.CutLeft(2);
		};
		control("Play", Icon::Play, "Play (Ctrl+P)", playing && !paused, !playing || paused, playing ? nullptr : &Style::AccentBright,
			[this] { playing ? Pause() : Play(); });
		control("Pause", Icon::Pause, "Pause (Ctrl+Shift+P)", paused, playing, nullptr, [this] { Pause(); });
		control("Stop", Icon::Stop, "Stop, and put everything back (Ctrl+P)", false, playing, playing ? &Style::TextStrong : nullptr, [this] { Stop(); });
		control("Step", Icon::Step, "One step (F10)", false, playing, nullptr, [this] { Step(); });
		gui.PopId();
	}

	void Editor::StatusBar(Rect bar)
	{
		gui.Fill(bar, playing ? Style::AccentDeep : Style::Bar);
		gui.Fill({ bar.X, bar.Y, bar.W, 1 }, Style::Border);
		bar = bar.Inset(10, 0);
		const Color dim = playing ? Style::Text : Style::TextDim;
		const std::string backend = std::string(Engine::ToString(engine.GetGraphicsBackend())) +
			(engine.GetFPS() > 0 ? "    " + std::to_string(engine.GetFPS()) + " fps" : std::string()); // Counted over a second first.
		gui.Text(backend, bar.CutRight(gui.MeasureText(backend) + 4), dim, Align::Right);
		bar.CutRight(24);
		const std::size_t count = session.GetDocument().GetCount();
		const std::string entities = (selection.empty() ? std::string() : std::to_string(selection.size()) + " of ") + std::to_string(count) +
			(count == 1 ? " entity" : " entities");
		gui.Text(entities, bar.CutRight(gui.MeasureText(entities) + 4), dim, Align::Right);
		bar.CutRight(24);

		for (const auto& builder : builders)
		{
			if (const std::string work = builder->GetStatus(); !work.empty())
			{
				gui.Text(work, bar.CutRight(gui.MeasureText(work) + 4), Style::AccentBright, Align::Right);
				bar.CutRight(24);
			}
		}

		if (!sceneProblems.empty())
		{
			const std::string text = std::to_string(sceneProblems.size()) + (sceneProblems.size() == 1 ? " problem" : " problems");
			const Rect place = bar.CutRight(gui.MeasureText(text) + 4);
			gui.Text(text, place, Style::Warning, Align::Right);
			std::string all;

			for (const std::string& problem : sceneProblems)
			{
				all += (all.empty() ? "" : "\n") + problem;
			}

			gui.Tooltip(place, all);
			bar.CutRight(24);
		}

		if (agentTransport.IsRunning())
		{
			// Somebody else may be changing things: never without a sign of it.
			const bool busy = seconds - agentLastTime < 3.0 && !agentLast.empty();
			const std::string text = busy ? "Agent: " + agentLast : std::string("Agent access");
			const Rect sign = bar.CutRight(gui.MeasureText(text) + 24);
			gui.PushId("Status");

			if (gui.Interact("Agents", sign).Clicked)
			{
				Defer([this] { ShowDialog(Dialog::Agents); });
			}

			gui.PopId();
			Rect inner = sign;
			gui.DrawIcon(Icon::Agent, inner.CutLeft(18), busy ? Style::AccentBright : dim, 14.0f);
			gui.Text(text, inner, busy ? Style::AccentBright : dim);
			bar.CutRight(24);
		}

		if (const std::size_t reading = content.GetPendingCount(); reading > 0)
		{
			const std::string text = "Reading " + content.GetPendingName() + (reading > 1 ? " and " + std::to_string(reading - 1) + " more" : "") + "...";
			gui.Text(text, bar.CutRight(gui.MeasureText(text)), Style::AccentBright);
			bar.CutRight(24);
		}

		if (exporter.IsRunning() || exportWaits)
		{
			const std::string text = "Exporting" + (exportWaits ? std::string() : " " + std::to_string(static_cast<int>(exporter.GetProgress() * 100.0f)) + "%");
			const Rect sign = bar.CutRight(gui.MeasureText(text) + 4);
			gui.Text(text, sign, Style::AccentBright, Align::Right);
			gui.PushId("Status");

			if (gui.Interact("Export", sign).Clicked)
			{
				Defer([this] { ShowDialog(Dialog::Export); });
			}

			gui.PopId();
			bar.CutRight(24);
		}

		if (build.IsRunning())
		{
			const std::string step = build.GetStep() + " ...";
			gui.DrawIcon(Icon::Build, bar.CutRight(16), Style::AccentBright, 14.0f);
			bar.CutRight(4);
			gui.Text(step, bar.CutRight(gui.MeasureText(step) + 4), Style::AccentBright, Align::Right);
			bar.CutRight(24);
		}

		if (seconds < statusUntil)
		{
			if (statusLevel != LogLevel::Info)
			{
				gui.DrawIcon(statusLevel == LogLevel::Error ? Icon::Error : Icon::Warning, bar.CutLeft(18),
					statusLevel == LogLevel::Error ? Style::Danger : Style::Warning, 14.0f);
			}

			gui.Text(status, bar, statusLevel == LogLevel::Error && !playing ? Style::Danger : Style::TextStrong); // Red cannot be read on blue.
		}
		else
		{
			gui.Text(PlaysAnother() ? std::string_view("The game is in another scene. The panels show the one you edit.")
					: playing		? (engine.IsFrozen() ? "Paused. What you change now is put back when you stop."
																	: "Playing. What you change now is put back when you stop.")
							 : !shownAsset.empty() ? std::string_view(shownAsset)
							 : scenePath.empty() ? std::string_view("This scene was never saved.") : std::string_view(scenePath),
				bar, dim);
		}
	}

	// --- Docking ----------------------------------------------------------------------

	void Editor::Docks(const Rect& area)
	{
		dockTargets.clear();
		gui.PushId("Dock");

		if (DockNode* node = settings.Layout.FindNode("Scene"); node && modes.Get() == ViewMode::Maximized)
		{
			DrawTabs(*node, area, nullptr);
			gui.PopId();
			return;
		}

		auto& floats = settings.Layout.GetFloats();

		// The pointer goes to what lies on top, so the order of drawing is no matter; the last
		// one is the front one.
		for (const auto& floating : floats)
		{
			DrawFloating(*floating, area);
		}

		DrawNode(settings.Layout.GetRoot(), area, "Split");
		gui.PopId();
		DropPanels(area);
	}

	void Editor::DrawNode(DockNode& node, const Rect& area, const std::string& name)
	{
		if (!node.IsSplit())
		{
			DrawTabs(node, area, nullptr);
			return;
		}

		const float length = node.Stacked ? area.H : area.W;
		const float smallest = std::min(node.Stacked ? 70.0f : 130.0f, length * 0.4f);
		const float first = std::round(std::clamp(length * node.Share, smallest, std::max(smallest, length - smallest)));
		Rect one = area;
		Rect other = node.Stacked ? one.CutBottom(length - first) : one.CutRight(length - first);
		const Rect handle = node.Stacked ? other.CutTop(SplitterWidth) : other.CutLeft(SplitterWidth);
		const Interaction it = gui.Interact(name, handle);
		gui.Fill(handle, Style::Window);

		if (it.Hovered || it.Held)
		{
			gui.SetCursor(node.Stacked ? CursorShape::ResizeVertical : CursorShape::ResizeHorizontal);
			gui.Fill(node.Stacked ? handle.Inset(0, 1) : handle.Inset(1, 0), it.Held ? Style::Accent : WithAlpha(Style::Accent, 0.6f));
		}

		if (it.Dragging && length > 0.0f)
		{
			const float at = node.Stacked ? gui.GetMouse().Y - area.Y : gui.GetMouse().X - area.X;
			node.Share = std::clamp(at, smallest, std::max(smallest, length - smallest)) / length;
		}

		DrawNode(*node.First, one, name + "1");
		DrawNode(*node.Second, other, name + "2");
	}

	void Editor::DrawTabs(DockNode& node, const Rect& area, DockFloat* floating)
	{
		Rect body = area;
		const Rect strip = body.CutTop(TabHeight);
		dockTargets.push_back({ node.Active, strip, body, floating != nullptr });

		if (gui.WasPressed() && gui.IsHovered(area))
		{
			activePanel = node.Active;

			if (activePanel != "Scene")
			{
				SetPlayInput(false);
			}
		}

		gui.Fill(strip, Style::Bar);
		gui.Fill({ strip.X, strip.Bottom() - 1, strip.W, 1 }, Style::Border);
		Rect rest = strip;
		rest.CutLeft(2);
		gui.PushId("Tab");

		for (const std::string& panel : node.Tabs)
		{
			const bool active = node.Active == panel;
			const std::string label = panel == "Scene" && playing ? std::string("Game") : panel;
			const float width = gui.MeasureText(label) + 36.0f + (panel != "Scene" ? 16.0f : 0.0f);
			Rect tab = rest.CutLeft(width);
			rest.CutLeft(1);
			const bool over = gui.IsHovered(tab);

			// Before the tab itself, whose place it is in.
			if (panel != "Scene")
			{
				const Rect cross = Rect{ tab.Right() - 19, tab.Y, 16, tab.H }.Center(14, 14);

				if (over || active)
				{
					const Interaction close = gui.Interact("Close " + panel, cross);

					if (close.Clicked)
					{
						Defer(
							[this, panel]
							{
								settings.Layout.Close(panel);
							});
					}
				}
			}

			const Interaction it = gui.Interact(panel, tab);

			if (it.Pressed)
			{
				node.Active = panel;
				activePanel = panel;
			}

			if (it.DoubleClicked && panel == "Scene")
			{
				Defer([this] { ToggleViewMode(ViewMode::Maximized); });
			}

			if (it.DragStarted && modes.Get() == ViewMode::Normal)
			{
				gui.StartDrag({ "panel", panel, label }); // The scene docks as well, but does not float.
			}

			if (it.RightClicked)
			{
				gui.OpenPopup("Menu " + panel, { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
			}

			const Rect shown{ tab.X, tab.Y + 2, tab.W, tab.H - 2 };

			if (active)
			{
				gui.Fill({ shown.X, shown.Y, shown.W, shown.H }, Style::Panel);
				gui.Fill({ shown.X, shown.Y, shown.W, 2 }, activePanel == panel ? Style::Accent : Style::BorderStrong);
			}
			else if (it.Hovered)
			{
				gui.Fill(shown, Style::Header);
			}

			Rect inner = shown.Inset(8, 0);
			const PluginPanel* added = plugins.FindPanel(panel);
			gui.DrawIcon(added ? added->Symbol : PanelIcon(panel), inner.CutLeft(14), active ? Style::Accent : Style::TextFaint, 14.0f);
			inner.CutLeft(6);
			gui.Text(label, inner, active ? Style::TextStrong : Style::TextDim);

			if (panel != "Scene" && (over || active))
			{
				const Rect cross = Rect{ tab.Right() - 19, tab.Y + 1, 16, tab.H }.Center(14, 14);
				gui.DrawIcon(Icon::Close, cross, gui.IsHovered(cross) ? Style::TextStrong : Style::TextFaint, 14.0f);
			}

			const std::vector<Gui::MenuItem> menu{
				{ .Label = floating ? "Dock" : "Float",
					.Enabled = panel != "Scene",
					.Action =
						[this, panel, floating = floating != nullptr, area]
					{
						Defer(
							[this, panel, floating, area]
							{
								if (floating)
								{
									settings.Layout.Close(panel);
									settings.Layout.Show(panel);
								}
								else
								{
									settings.Layout.Float(panel, area.X + 40, area.Y + 40, std::clamp(area.W, 260.0f, 520.0f), std::clamp(area.H, 220.0f, 460.0f));
								}
							});
					} },
				{ .Label = "Close",
					.Enabled = panel != "Scene",
					.Action =
						[this, panel]
					{
						Defer(
							[this, panel]
							{
								settings.Layout.Close(panel);
							});
					} },
			};
			gui.Menu("Menu " + panel, menu);
		}

		// The rest of the strip moves a floating panel.
		if (floating)
		{
			const Interaction it = gui.Interact("Move " + node.Active, rest);

			if (it.Dragging)
			{
				floating->X += it.Delta.X;
				floating->Y += it.Delta.Y;
			}
		}

		gui.PopId();
		Panel(node.Active, body);
	}

	void Editor::DrawFloating(DockFloat& floating, const Rect& area)
	{
		floating.W = std::clamp(floating.W, 200.0f, std::max(200.0f, area.W));
		floating.H = std::clamp(floating.H, 120.0f, std::max(120.0f, area.H));
		floating.X = std::clamp(floating.X, area.X - floating.W + 80.0f, area.Right() - 80.0f);
		floating.Y = std::clamp(floating.Y, area.Y, area.Bottom() - TabHeight);
		const Rect place{ floating.X, floating.Y, floating.W, floating.H };
		gui.BeginFloating(place);

		if (gui.WasPressed() && gui.IsHovered(place))
		{
			// To the front.
			Defer(
				[this, panel = floating.Node.Active]
				{
					auto& floats = settings.Layout.GetFloats();
					const auto found = std::find_if(floats.begin(), floats.end(),
						[&](const auto& entry)
						{
							return &entry->Node == settings.Layout.FindNode(panel);
						});

					if (found != floats.end())
					{
						std::rotate(found, found + 1, floats.end());
					}
				});
		}

		gui.PushId("Float " + floating.Node.Tabs.front());
		const Interaction corner = gui.Interact("Corner", { place.Right() - 12, place.Bottom() - 12, 12, 12 });
		const Interaction right = gui.Interact("Right", { place.Right() - 4, place.Y + TabHeight, 4, place.H - TabHeight });
		const Interaction bottom = gui.Interact("Bottom", { place.X, place.Bottom() - 4, place.W, 4 });

		if (corner.Hovered || corner.Held)
		{
			gui.SetCursor(CursorShape::Move);
		}
		else if (right.Hovered || right.Held)
		{
			gui.SetCursor(CursorShape::ResizeHorizontal);
		}
		else if (bottom.Hovered || bottom.Held)
		{
			gui.SetCursor(CursorShape::ResizeVertical);
		}

		floating.W += (corner.Dragging ? corner.Delta.X : 0.0f) + (right.Dragging ? right.Delta.X : 0.0f);
		floating.H += (corner.Dragging ? corner.Delta.Y : 0.0f) + (bottom.Dragging ? bottom.Delta.Y : 0.0f);
		gui.Shadow(place, 4.0f);
		gui.Box(place, Style::Panel, Style::BorderStrong, 2.0f);
		DrawTabs(floating.Node, place.Inset(1), &floating);
		gui.Box(place, Color{ 0, 0, 0, 0 }, activePanel == floating.Node.Active ? WithAlpha(Style::Accent, 0.8f) : Style::BorderStrong, 2.0f);
		gui.PopId();
		gui.EndFloating();
	}

	void Editor::DropPanels(const Rect& area)
	{
		const DragPayload* drag = gui.GetDrag();

		if (!drag || drag->Type != "panel")
		{
			return;
		}

		const std::string panel = drag->Data;
		const Point mouse = gui.GetMouse();
		const bool isScene = panel == "Scene";
		const DockNode* own = settings.Layout.FindNode(panel);
		Rect preview;
		std::function<void()> action;

		// Floating stacks lie on top; the last of them is the front one.
		const DockTarget* target = nullptr;

		for (const DockTarget& candidate : dockTargets)
		{
			const Rect all{ candidate.Strip.X, candidate.Strip.Y, candidate.Strip.W, candidate.Strip.H + candidate.Body.H };

			if (all.Contains(mouse) && (!target || candidate.Floating))
			{
				target = &candidate;
			}
		}

		if (!area.Contains(mouse))
		{
			target = nullptr;
		}

		constexpr float edge = 14.0f;
		const auto root = [&](DockSide side)
		{
			action = [this, panel, side]
			{
				settings.Layout.DockRoot(panel, side);
			};
		};

		if (!target)
		{
		}
		else if (!target->Floating && mouse.X < area.X + edge)
		{
			preview = { area.X, area.Y, area.W * 0.25f, area.H };
			root(DockSide::Left);
		}
		else if (!target->Floating && mouse.X > area.Right() - edge)
		{
			preview = { area.Right() - area.W * 0.25f, area.Y, area.W * 0.25f, area.H };
			root(DockSide::Right);
		}
		else if (!target->Floating && mouse.Y > area.Bottom() - edge)
		{
			preview = { area.X, area.Bottom() - area.H * 0.25f, area.W, area.H * 0.25f };
			root(DockSide::Bottom);
		}
		else if (target->Strip.Contains(mouse))
		{
			if (!(isScene && target->Floating))
			{
				// Between the tabs, where it would be put in.
				const DockNode* node = settings.Layout.FindNode(target->Panel);
				float x = target->Strip.X + 2;
				int index = 0;

				for (const std::string& tab : node->Tabs)
				{
					const float width = gui.MeasureText(tab) + 36.0f + (tab != "Scene" ? 16.0f : 0.0f) + 1.0f;

					if (mouse.X < x + width * 0.5f)
					{
						break;
					}

					x += width;
					++index;
				}

				preview = { x - 1, target->Strip.Y + 2, 3, target->Strip.H - 3 };
				action = [this, panel, other = target->Panel, index]
				{
					settings.Layout.Dock(panel, other, DockSide::Center, index);
				};
			}
		}
		else
		{
			const Rect& body = target->Body;
			const float x = (mouse.X - body.X) / std::max(1.0f, body.W);
			const float y = (mouse.Y - body.Y) / std::max(1.0f, body.H);
			const float sides[4] = { x, 1.0f - x, y, 1.0f - y };
			const int nearest = static_cast<int>(std::min_element(std::begin(sides), std::end(sides)) - std::begin(sides));
			const bool ownAlone = own && own == settings.Layout.FindNode(target->Panel) && own->Tabs.size() == 1;

			if (!target->Floating && sides[nearest] < 0.27f && !ownAlone)
			{
				const auto side = static_cast<DockSide>(nearest + 1);
				const float part = 0.33f;
				preview = body;
				preview = side == DockSide::Left ? preview.CutLeft(body.W * part)
					: side == DockSide::Right	 ? preview.CutRight(body.W * part)
					: side == DockSide::Top		 ? preview.CutTop(body.H * part)
												 : preview.CutBottom(body.H * part);
				action = [this, panel, other = target->Panel, side]
				{
					settings.Layout.Dock(panel, other, side);
				};
			}
			else if (target->Panel == "Scene" || ownAlone)
			{
				// Over the picture it stays where it is let go.
				if (!isScene)
				{
					preview = { mouse.X - 60, mouse.Y - 13, 360, 340 };
					action = [this, panel, preview]
					{
						settings.Layout.Float(panel, preview.X, preview.Y, preview.W, preview.H);
					};
				}
			}
			else if (!(isScene && target->Floating))
			{
				preview = body;
				action = [this, panel, other = target->Panel]
				{
					settings.Layout.Dock(panel, other, DockSide::Center);
				};
			}
		}

		if (action)
		{
			gui.BeginOverlay();
			gui.Box(preview, WithAlpha(Style::Accent, 0.28f), Style::Accent, 2.0f, 2.0f);
			gui.EndOverlay();
		}

		if (gui.TakeDrop("panel") && action)
		{
			Defer(
				[this, action, panel]
				{
					action();
					activePanel = panel;
					SaveSettings();
				});
		}
	}

	void Editor::Panel(const std::string& name, const Rect& area)
	{
		if (name == "Scene")
		{
			gui.PushId(name);
			ScenePanel(area); // The picture lies under the interface: nothing is painted here.
			gui.PopId();
			return;
		}

		gui.Fill(area, Style::Panel);
		gui.PushClip(area);

		// Named by the panel alone, wherever it is docked.
		gui.PushRoot(name);

		if (name == "Entities")
		{
			EntitiesPanel(area);
		}
		else if (name == "Inspector")
		{
			InspectorPanel(area);
		}
		else if (name == "Assets")
		{
			AssetsPanel(area);
		}
		else if (name == "Console")
		{
			ConsolePanel(area);
		}
		else if (name == "History")
		{
			HistoryPanel(area);
		}
		else if (name == "Plugins")
		{
			PluginsPanel(area);
		}
		else if (name == AnimationDesk::PanelName)
		{
			animation.Panel(area);
		}
		else
		{
			plugins.DrawPanel(name, gui, area);
		}

		gui.PopRoot();
		gui.PopClip();
	}

	// --- Dialogs ----------------------------------------------------------------------

	void Editor::ShowDialog(Dialog which)
	{
		dialog = which;
		dialogError.clear();
		dialogFresh = true;

		if (which == Dialog::SaveAs)
		{
			dialogText = scenePath.empty() ? std::string("Main") : GetSceneTitle();
		}
		else if (which == Dialog::NewProject)
		{
			dialogText = "My Game";
			dialogText2 = settings.LastFolder;

			if (dialogText2.empty())
			{
				const auto documents = Swim::Platform::WindowSystem::GetUserFolder(Swim::Platform::UserFolder::Documents);
				dialogText2 = documents.empty() ? std::string() : PathToUtf8(documents / "Swim Projects");
			}
		}
	}

	void Editor::Confirm(std::string title, std::string text, std::string choice, std::function<void()> action)
	{
		dialogTitle = std::move(title);
		dialogText = std::move(text);
		dialogChoice = std::move(choice);
		dialogAction = std::move(action);
		ShowDialog(Dialog::Confirm);
	}

	void Editor::CloseDialog()
	{
		dialog = Dialog::None;
		dialogAction = {};
	}

	Rect Editor::FormRow(Rect& area, std::string_view label)
	{
		Rect row = area.CutTop(24);
		area.CutTop(4);
		gui.Text(label, row.CutLeft(150), Style::TextDim);
		return row;
	}

	void Editor::Dialogs()
	{
		if (opening)
		{
			// Nothing can be changed that the scene to come would take away. Most are there at once.
			if (seconds - opening->Since > 0.25)
			{
				if (auto area = gui.BeginDialog("Dialog", 400, 96, "Opening"))
				{
					gui.Text(opening->Path, *area, Style::Text, Align::Center, 13.0f);
					gui.EndDialog();
				}
			}

			return;
		}

		if (dialog == Dialog::None)
		{
			return;
		}

		const bool escape = gui.KeyPressed(KeyCode::Escape) && !gui.WantsText();
		const auto question = [&](const char* title, const std::string& text, std::vector<std::pair<const char*, std::function<void()>>> choices)
		{
			const float height = gui.TextBlock(text, { 0, 0, 404, 1000 }, Style::Text, 13.0f, Font::Regular, false);

			if (auto area = gui.BeginDialog("Dialog", 440, std::max(150.0f, 104.0f + height), title))
			{
				Rect buttons = area->CutBottom(28);
				gui.TextBlock(text, *area, Style::Text, 13.0f);
				bool primary = true;

				for (const auto& [label, action] : choices)
				{
					const float width = std::max(84.0f, gui.MeasureText(label) + 26.0f);

					if (gui.Button(label, buttons.CutRight(width), true, primary) || (primary && gui.KeyPressed(KeyCode::Enter)))
					{
						Defer(action);
					}

					primary = false;
					buttons.CutRight(8);
				}

				gui.EndDialog();
			}
		};
		const auto cancel = [this]
		{
			CloseDialog();
		};

		switch (dialog)
		{
		case Dialog::Unsaved:
			question("Save the changes?", "\"" + GetSceneTitle() + "\" has changes that are not saved.",
				{ { "Save",
					  [this]
					  {
						  auto action = dialogAction;
						  CloseDialog();

						  if (scenePath.empty() && shownAsset.empty())
						  {
							  ShowDialog(Dialog::SaveAs);
							  dialogAction = action;
						  }
						  else if (Save() && action)
						  {
							  action();
						  }
					  } },
					{ "Don't Save",
						[this]
						{
							auto action = dialogAction;
							CloseDialog();

							if (stages.empty())
							{
								ClearRecovery(GetRecoveryFolder(*project));
							}

							action();
						} },
					{ "Cancel", cancel } });
			break;
		case Dialog::Recover:
			question("Work was left unsaved",
				"The editor did not close properly the last time. There is a copy of " +
					(recovered->Scene.empty() ? std::string("a scene that was never saved") : "\"" + recovered->Scene + "\"") + " with " +
					std::to_string(recovered->Document.GetCount()) + " entities from then. Open it? It is not saved until you save it.",
				{ { "Recover",
					  [this]
					  {
						  scenePath = recovered->Scene;
						  Engine::UpgradeDocument(types, recovered->Document);
						  session.Open(std::move(recovered->Document));
						  session.ReplaceAssets(std::move(recovered->Assets));
						  session.MarkUnsaved();
						  recovered.reset();
						  selection.clear();
						  CloseDialog();
						  Say("The unsaved work is back.");
					  } },
					{ "Discard",
						[this]
						{
							recovered.reset();
							ClearRecovery(GetRecoveryFolder(*project));
							CloseDialog();
						} } });
			break;
		case Dialog::Confirm:
			question(dialogTitle.c_str(), dialogText,
				{ { dialogChoice.c_str(),
					  [this]
					  {
						  const auto action = dialogAction;
						  CloseDialog();
						  action();
					  } },
					{ "Cancel", cancel } });
			break;
		case Dialog::Message:
			question("Swim Editor", dialogText, { { "OK", cancel } });
			break;
		case Dialog::Trust:
			question("Run the code of this project?",
				project->Name + " comes with C++ code" + (project->Module.empty() ? " for the editor" : "") +
					" that would be built and run on this computer with your rights:\n\n" + PathToUtf8(project->GetFolder()) +
					"\n\nSay yes only when you know where it comes from. Without it the project opens as it is, and its own components do nothing.",
				{ { "Keep It Off", cancel },
					{ "Trust This Folder",
						[this]
						{
							CloseDialog();
							TrustProject();
						} } });
			break;
		case Dialog::NewPlugin:
			NewPluginDialog();
			break;
		case Dialog::DeleteAsset:
			question("Delete this file?", selectedAsset + "\n\nIt is moved to .swim/Trash in the project folder. Undo does not bring it back.",
				{ { "Delete",
					  [this]
					  {
						  CloseDialog();
						  TrashAsset(selectedAsset);
					  } },
					{ "Cancel", cancel } });
			break;
		case Dialog::NewProject:
			NewProjectDialog();
			break;
		case Dialog::SaveAs:
			SaveAsDialog();
			break;
		case Dialog::OpenScene:
			OpenSceneDialog();
			break;
		case Dialog::Preferences:
			PreferencesDialog();
			break;
		case Dialog::ProjectSettings:
			ProjectSettingsDialog();
			break;
		case Dialog::Shortcuts:
			ShortcutsDialog();
			break;
		case Dialog::Agents:
			AgentDialog();
			break;
		case Dialog::Export:
			ExportDialog();
			break;
		default:
			break;
		}

		dialogFresh = false;

		if (escape && dialog != Dialog::Recover)
		{
			Defer(cancel);
		}
	}

	void Editor::NewProjectDialog()
	{
		if (auto area = gui.BeginDialog("Dialog", 560, 236, "New Project"))
		{
			Rect buttons = area->CutBottom(28);

			if (dialogFresh)
			{
				gui.FocusText("Name");
			}

			gui.TextField("Name", FormRow(*area, "Name"), dialogText);
			Rect row = FormRow(*area, "Folder");
			const Rect browse = row.CutRight(84);
			row.CutRight(6);
			gui.TextField("Folder", row, dialogText2);

			if (gui.Button("Browse...", browse))
			{
				engine.GetPlatformSystem().GetWindowSystem().ShowOpenFolderDialog(engine.GetWindow(), PathFromUtf8(dialogText2),
					[this](std::optional<std::filesystem::path> chosen)
					{
						if (chosen)
						{
							dialogText2 = PathToUtf8(*chosen);
						}
					});
			}

			const bool usable = Engine::IsUsableName(dialogText) && !dialogText2.empty();
			const auto target = PathFromUtf8(dialogText2) / PathFromUtf8(dialogText);
			gui.TextBlock(!dialogError.empty() ? dialogError
					: !usable				   ? std::string("The name may have letters, digits, spaces, - and _.")
											   : "Makes " + PathToUtf8(target),
				{ area->X + 150, area->Y + 2, area->W - 150, 40 }, dialogError.empty() ? Style::TextDim : Style::Danger, Style::SmallSize);

			if (gui.Button("Create", buttons.CutRight(96), usable, true) || (usable && gui.KeyPressed(KeyCode::Enter)))
			{
				Defer(
					[this, target]
					{
						std::string error;

						if (!CreateProject(target, dialogText, error))
						{
							dialogError = error;
							return;
						}

						settings.LastFolder = dialogText2;
						CloseDialog();
						OpenProject(target);
					});
			}

			buttons.CutRight(8);

			if (gui.Button("Cancel", buttons.CutRight(84)))
			{
				Defer([this] { CloseDialog(); });
			}

			gui.EndDialog();
		}
	}

	void Editor::SaveAsDialog()
	{
		if (auto area = gui.BeginDialog("Dialog", 480, 178, "Save Scene As"))
		{
			Rect buttons = area->CutBottom(28);

			if (dialogFresh)
			{
				gui.FocusText("Name");
			}

			gui.TextField("Name", FormRow(*area, "Name"), dialogText);
			const bool usable = Engine::IsUsableName(dialogText);
			const std::string path = "Scenes/" + dialogText + std::string(Engine::SceneExtension);
			std::error_code code;
			const bool exists = usable && path != scenePath && std::filesystem::exists(project->Resolve(path), code);
			gui.Text(!usable ? std::string("The name may have letters, digits, spaces, - and _.")
					: exists ? "Replaces the scene that has this name."
							 : path,
				{ area->X + 150, area->Y, area->W - 150, 20 }, exists ? Style::Warning : Style::TextDim, Align::Left, Style::SmallSize);

			if (gui.Button(exists ? "Replace" : "Save", buttons.CutRight(96), usable, true) || (usable && !exists && gui.KeyPressed(KeyCode::Enter)))
			{
				Defer(
					[this, path]
					{
						auto action = dialogAction;
						CloseDialog();

						if (SaveTo(path) && action)
						{
							action();
						}
					});
			}

			buttons.CutRight(8);

			if (gui.Button("Cancel", buttons.CutRight(84)))
			{
				Defer([this] { CloseDialog(); });
			}

			gui.EndDialog();
		}
	}

	void Editor::OpenSceneDialog()
	{
		if (auto area = gui.BeginDialog("Dialog", 480, 380, "Open Scene"))
		{
			Rect buttons = area->CutBottom(28);
			area->CutBottom(10);
			std::vector<std::string> scenes;
			CollectAssets(Engine::SceneExtension, scenes);
			gui.Box(*area, Style::Field, Style::Border, Style::Radius);
			const Rect inner = area->Inset(1);
			Rect rows = gui.BeginScroll("Scenes", inner, static_cast<float>(scenes.size()) * 26.0f);

			if (scenes.empty())
			{
				gui.Text("This project has no saved scene yet.", inner, Style::TextDim, Align::Center);
			}

			for (const std::string& path : scenes)
			{
				Rect row = rows.CutTop(26);
				const Interaction it = gui.Interact(path, row);

				if (it.Hovered || path == scenePath)
				{
					gui.Fill(row, it.Hovered ? Style::Selection : Style::SelectionQuiet);
				}

				row = row.Inset(8, 0);
				gui.DrawIcon(Icon::Scene, row.CutLeft(18), Style::Accent);
				row.CutLeft(6);

				if (path == project->StartupScene)
				{
					gui.Text("start", row, Style::TextFaint, Align::Right);
				}

				gui.Text(path, row, Style::Text);

				if (it.Clicked)
				{
					Defer(
						[this, path]
						{
							CloseDialog();
							WhenSaved(
								[this, path]
								{
									OpenScene(path);
								});
						});
				}
			}

			gui.EndScroll(static_cast<float>(scenes.size()) * 26.0f);

			if (gui.Button("Cancel", buttons.CutRight(84)))
			{
				Defer([this] { CloseDialog(); });
			}

			gui.EndDialog();
		}
	}

	void Editor::PreferencesDialog()
	{
		if (auto area = gui.BeginDialog("Dialog", 480, 422, "Editor Settings"))
		{
			Rect buttons = area->CutBottom(28);
			const std::vector<std::string> scales{ "As the display", "100 %", "125 %", "150 %", "175 %", "200 %" };
			constexpr double factors[] = { 0.0, 1.0, 1.25, 1.5, 1.75, 2.0 };
			std::string chosen = scales[0];

			for (std::size_t i = 0; i < scales.size(); ++i)
			{
				chosen = settings.InterfaceScale == factors[i] ? scales[i] : chosen;
			}

			if (gui.Combo("Interface size", FormRow(*area, "Interface size"), chosen, scales))
			{
				const auto index = static_cast<std::size_t>(std::find(scales.begin(), scales.end(), chosen) - scales.begin());
				Defer([this, factor = factors[index]] { settings.InterfaceScale = factor; });
			}

			gui.Number("Camera speed", FormRow(*area, "Camera speed (m/s)"), settings.CameraSpeed, { .Min = MinCameraSpeed, .Max = MaxCameraSpeed });
			gui.Number("Mouse", FormRow(*area, "Mouse (degrees/pixel)"), settings.MouseSensitivity, { .Min = 0.01, .Max = 2.0, .Step = 0.002 });
			gui.Number("Snap move", FormRow(*area, "Snap: move (m)"), settings.SnapMove, { .Min = 0.001, .Max = 1000.0 });
			gui.Number("Snap angle", FormRow(*area, "Snap: angle (degrees)"), settings.SnapAngle, { .Min = 0.1, .Max = 180.0 });
			gui.Number("Snap scale", FormRow(*area, "Snap: scale"), settings.SnapScale, { .Min = 0.001, .Max = 10.0 });
			gui.Number("Autosave", FormRow(*area, "Recovery copy every (s)"), settings.AutosaveSeconds, { .Min = 10.0, .Max = 3600.0, .Integer = true });
			gui.TextField("Code editor", FormRow(*area, "Code editor"), settings.CodeEditor, "Found by itself, or: program {file} {line}");
			gui.Checkbox("Reopen", FormRow(*area, "Open the last project"), settings.ReopenLast);
			const std::vector<std::string> modeNames(std::begin(ViewModeNames), std::end(ViewModeNames));
			std::string playView(ToString(settings.PlayView));

			if (gui.Combo("Play view", FormRow(*area, "When Play starts"), playView, modeNames))
			{
				Defer([this, wanted = ReadViewMode(playView)] { SetPlayView(wanted.value_or(ViewMode::Normal)); });
			}

			if (gui.Button("Close", buttons.CutRight(84), true, true))
			{
				Defer(
					[this]
					{
						CloseDialog();
						SaveSettings();
					});
			}

			gui.EndDialog();
		}
	}

	void Editor::ProjectSettingsDialog()
	{
		if (auto area = gui.BeginDialog("Dialog", 560, project->OlderSettingsFolder.empty() ? 346 : 378, "Project Settings"))
		{
			Rect buttons = area->CutBottom(28);
			bool changed = false;
			std::string name = project->Name;

			if (gui.TextField("Name", FormRow(*area, "Name"), name).Changed && Engine::IsUsableName(name))
			{
				project->Name = name;
				settings.Remember(PathToUtf8(project->GetFile()), name);
				changed = true;
			}

			std::vector<std::string> scenes;
			CollectAssets(Engine::SceneExtension, scenes);
			changed |= gui.Combo("Start scene", FormRow(*area, "Default scene"), project->StartupScene, scenes);
			std::string game = project->Module;
			const auto edit = gui.TextField("Game code", FormRow(*area, "Game code"), game, "None (the name in SWIM_GAME)");

			if (edit.Committed && game != project->Module && (game.empty() || Engine::IsCodeName(game)))
			{
				project->Module = game;
				changed = true;
				Defer(
					[this]
					{
						if (playing)
						{
							Stop();
						}

						UseModule(project->Module);
						Respawn();
					});
			}

			Rect company = FormRow(*area, "Company");
			gui.Tooltip(company, "An exported game keeps its settings in a folder of this name. Empty: the game's own name.");
			changed |= gui.TextField("Company", company, project->Company, "None").Changed;
			const auto pathList = [&](std::vector<std::string>& list, const char* label, const char* help, const char* example)
			{
				std::string all;

				for (const std::string& path : list)
				{
					all += (all.empty() ? "" : ", ") + path;
				}

				const Rect row = FormRow(*area, label);
				gui.Tooltip(row, help);

				if (!gui.TextField(label, row, all, example).Changed)
				{
					return;
				}

				list.clear();
				std::istringstream stream(all);

				for (std::string path; std::getline(stream, path, ',');)
				{
					path.erase(0, path.find_first_not_of(' ') == std::string::npos ? path.size() : path.find_first_not_of(' '));
					path.erase(path.find_last_not_of(" /") + 1);

					if (!path.empty())
					{
						list.push_back(path);
					}
				}

				changed = true;
			};
			pathList(project->AlwaysExport, "Always export",
				"Files and folders under Assets that an exported game takes along although no scene uses them, with commas between them.",
				"Such as Sounds, Data/Levels.json");
			pathList(project->EngineAssets, "Engine files",
				"Folders of the engine's own Assets that the game code reads, with commas between them. An export takes them along.", "Such as Textures/Surfaces");
			Rect film = FormRow(*area, "Startup film");
			gui.Tooltip(film, "A film over the window while an exported game loads: a file under Assets, or the engine's own, Intro/SwimEngine.mp4. A key or click skips it.");
			changed |= gui.TextField("Startup film", film, project->StartupFilm, "None").Changed;
			changed |= gui.Checkbox("Export DLSS", FormRow(*area, "Export DLSS"), project->ExportUpscaling);
			Rect older = FormRow(*area, "Older settings");
			gui.Tooltip(older, "Company/Program: where the game's settings were kept before it was a project. A player's first start takes them over. The old file is only read.");
			changed |= gui.TextField("Older settings", older, project->OlderSettingsFolder, "None").Changed;

			if (!project->OlderSettingsFolder.empty())
			{
				pathList(project->OlderSettingsVariables, "Settings taken", "How the names of the variables to take over begin, with commas between them.", "Such as mygame_");
			}

			gui.Text(PathToUtf8(project->GetFolder()), FormRow(*area, "Folder"), Style::TextDim);

			if (changed)
			{
				std::string error;

				if (!project->Save(&error))
				{
					Say("The project file could not be written: " + error, LogLevel::Error);
				}
			}

			if (gui.Button("Close", buttons.CutRight(84), true, true))
			{
				Defer([this] { CloseDialog(); });
			}

			gui.EndDialog();
		}
	}

	void Editor::ShortcutsDialog()
	{
		const float height = 96.0f + static_cast<float>(std::size(ShortcutList)) * 20.0f;

		if (auto area = gui.BeginDialog("Dialog", 560, height, "Keys and Mouse"))
		{
			Rect buttons = area->CutBottom(28);

			for (const auto& [what, keys] : ShortcutList)
			{
				Rect row = area->CutTop(20);
				gui.Text(what, row.CutLeft(268), Style::TextDim);
				gui.Text(keys, row, Style::Text);
			}

			if (gui.Button("Close", buttons.CutRight(84), true, true))
			{
				Defer([this] { CloseDialog(); });
			}

			gui.EndDialog();
		}
	}

	// --- Launcher ---------------------------------------------------------------------

	void Editor::BrowseForProject()
	{
		const auto start = settings.LastFolder.empty() ? std::filesystem::path() : PathFromUtf8(settings.LastFolder);
		engine.GetPlatformSystem().GetWindowSystem().ShowOpenFileDialog(engine.GetWindow(), { { "Swim project", "swimproject" } }, start,
			[this](std::optional<std::filesystem::path> chosen)
			{
				if (chosen)
				{
					Defer(
						[this, path = *chosen]
						{
							OpenProject(path);
						});
				}
			});
	}

	bool Editor::CreateProject(const std::filesystem::path& folder, const std::string& name, std::string& error)
	{
		auto made = Engine::Project::Create(folder, name, &error);

		if (!made)
		{
			return false;
		}

		// Something to look at and to press Play on: a floor, a cube that turns, light, camera.
		using Engine::Value;
		const auto write = [&](const char* file, std::vector<std::pair<const char*, Value>> values)
		{
			Engine::ValueObject fields = types.Find("Material")->GetDefaults();

			for (auto& [field, value] : values)
			{
				SetField(fields, field, value);
			}

			return Swim::Platform::WriteFileAtomic(made->GetAssetsFolder() / "Materials" / file, Engine::DumpFields(fields), &error);
		};

		if (!write("Floor.swimmat",
				{ { "BaseColor", Value::MakeColor(0.03f, 0.035f, 0.045f) }, { "Pattern", Value::MakeEnum("Grid") }, { "Roughness", Value::MakeFloat(0.7) },
					{ "PatternColor", Value::MakeColor(0.06f, 0.12f, 0.2f) }, { "PatternCells", Value::MakeInt(20) } }) ||
			!write("Blue.swimmat", { { "BaseColor", Value::MakeColor(0.01f, 0.2f, 0.9f) }, { "Roughness", Value::MakeFloat(0.35) } }))
		{
			return false;
		}

		made->Module = Engine::MakeCodeName(name);

		if (!WriteStarterCode(folder, made->Module, &error))
		{
			return false;
		}

		EditSession starter;
		starter.Open(MakeNewScene(types, "Main"));
		const auto add = [&](const char* entity, const Placement& placement, const char* shape, const char* material, bool turns)
		{
			Engine::EntityRecord record = MakeEntity(entity, placement);
			record.Components.push_back(MakeComponent(*types.Find("Mesh")));
			SetField(record.Components.back().Fields, "Shape", Value::MakeEnum(shape));
			SetField(record.Components.back().Fields, "Material", Value::MakeAsset(material));

			if (turns)
			{
				record.Components.push_back(MakeComponent(*types.Find("Rotator")));
			}

			AddEntity(starter, std::move(record));
		};
		add("Floor", { glm::vec3(0.0f), glm::vec3(0.0f), { 20.0f, 1.0f, 20.0f } }, "Plane", "Materials/Floor.swimmat", false);
		add("Cube", { { 0.0f, 1.0f, 0.0f }, { 0.0f, 25.0f, 0.0f }, glm::vec3(1.0f) }, "Cube", "Materials/Blue.swimmat", true);

		if (!Engine::SaveSceneFile(made->GetScenesFolder() / "Main.swimscene", starter.GetDocument(), &error))
		{
			return false;
		}

		made->StartupScene = "Scenes/Main.swimscene";
		Trust(folder); // Its code is the editor's own.
		return made->Save(&error);
	}

	void Editor::FindSampleProjects()
	{
		launcherExtra.clear();
		std::error_code code;
		const std::filesystem::path samples = SWIM_EDITOR_PROJECTS;

		for (std::filesystem::directory_iterator it(samples, code), end; !code && it != end; it.increment(code))
		{
			const auto found = Engine::Project::Load(it->path());

			if (found)
			{
				launcherExtra.push_back({ PathToUtf8(found->GetFile()), found->Name, 0 });
			}
		}
	}

} // namespace SwimEditor
