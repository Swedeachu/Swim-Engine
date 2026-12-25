#include "Editor/App/Editor.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/SwimEngine.h"

#include <algorithm>

// Window > Plugins, the dialog that makes one, and whose code may run (docs/Editor.md, "Plugins"
// and "Trust").
namespace SwimEditor
{

	using Swim::Platform::KeyCode;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		// One spelling for a folder, whatever it was opened as.
		std::string FolderKey(const std::filesystem::path& folder)
		{
			std::error_code code;
			const auto whole = std::filesystem::weakly_canonical(folder, code);
			std::string text = PathToUtf8(code ? folder.lexically_normal() : whole);

			while (text.size() > 3 && (text.back() == '/' || text.back() == '\\'))
			{
				text.pop_back();
			}

#if defined(_WIN32)
			std::transform(text.begin(), text.end(), text.begin(),
				[](char c)
				{
					return c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
				});
#endif
			return text;
		}

	} // namespace

	bool Editor::IsTrusted(const std::filesystem::path& folder) const
	{
		const std::string key = FolderKey(folder);
		return options.TrustProjects || key.starts_with(FolderKey(SWIM_EDITOR_PROJECTS) + "/") ||
			std::any_of(settings.TrustedFolders.begin(), settings.TrustedFolders.end(),
				[&](const std::string& trusted)
				{
					return FolderKey(PathFromUtf8(trusted)) == key;
				});
	}

	void Editor::Trust(const std::filesystem::path& folder)
	{
		if (!IsTrusted(folder))
		{
			settings.TrustedFolders.push_back(PathToUtf8(folder));
			SaveSettings();
		}
	}

	void Editor::TrustProject()
	{
		if (!project || !codeOff)
		{
			return;
		}

		Trust(project->GetFolder());
		codeOff = false; // Plugins see it by themselves.

		if (project->Module.empty())
		{
			return;
		}

		std::error_code code;

		// What is there may be older than the sources; but it is what the project came with.
		if (std::filesystem::exists(GetModuleFile(project->Module), code) && TakeNewModule())
		{
			Say("The code of " + project->Name + " is on.");
			return;
		}

		Build();
	}

	void Editor::PluginsPanel(Rect area)
	{
		Rect bar = area.CutTop(32).Inset(8, 4);

		if (gui.Button("New Plugin...", bar.CutLeft(110)))
		{
			Defer([this] { ShowDialog(Dialog::NewPlugin); });
		}

		bar.CutLeft(6);

		if (gui.IconButton("Look Again", Icon::Refresh, bar.CutLeft(26), "Look for new plugin folders"))
		{
			Defer([this] { plugins.ProjectOpened(); });
		}

		bar.CutLeft(8);
		gui.Text(plugins.GetStep(), bar, Style::TextDim, Align::Left, Style::SmallSize);
		gui.Fill(area.CutTop(1), Style::Border);

		const Rect whole = area;
		Rect rows = gui.BeginScroll("List", area);
		const float top = rows.Y;

		if (plugins.GetEntries().empty())
		{
			Rect text = rows.CutTop(60).Inset(12, 10);
			gui.TextBlock("No plugins. They lie in the Plugins folder of the project, and add panels, tools and more to the editor.", text, Style::TextFaint);
		}

		for (const auto& entry : plugins.GetEntries())
		{
			using State = Plugins::State;
			const std::string& name = entry->Manifest.Name;
			gui.PushId(name);
			const Rect inner{ whole.X + 12, rows.Y + 8, whole.W - 24, 1000 };
			Rect line = inner;
			Rect head = line.CutTop(22);
			bool on = entry->Now != State::Off;

			if (gui.Checkbox("On", head.CutLeft(20), on))
			{
				Defer([this, name, on] { plugins.Switch(name, on); });
			}

			head.CutLeft(4);
			const Rect code = head.CutRight(26);
			const Rect reload = head.CutRight(26);

			if (gui.IconButton("Source", Icon::Code, code, "Open its source"))
			{
				Defer([this, file = entry->Manifest.Folder / "Source" / PathFromUtf8(name + ".cpp")] { OpenSource({ PathToUtf8(file), 1, 0 }); });
			}

			if (gui.IconButton("Reload", Icon::Refresh, reload, "Build it and take the new one", false, entry->Now != State::Off && entry->Now != State::Building))
			{
				Defer([this, name] { plugins.Reload(name); });
			}

			const std::string state = entry->Now == State::Off ? "Off"
				: entry->Now == State::Waiting				   ? "Waiting"
				: entry->Now == State::Building				   ? "Building"
				: entry->Now == State::On					   ? "On"
															   : "Failed";
			gui.Text(state, head.CutRight(60), entry->Now == State::Failed ? Style::Danger : entry->Now == State::On ? Style::AccentBright : Style::TextDim, Align::Right);
			gui.Text(entry->Manifest.Label + "  " + entry->Manifest.Version, head, Style::TextStrong, Align::Left, Style::FontSize, Font::Bold);

			if (!entry->Manifest.Description.empty())
			{
				line.CutTop(gui.TextBlock(entry->Manifest.Description, line, Style::Text) + 2);
			}

			gui.Text(entry->OfProject ? "Of this project" : "For every project", line.CutTop(18), Style::TextFaint, Align::Left, Style::SmallSize);

			if (!entry->Problem.empty())
			{
				line.CutTop(gui.TextBlock(entry->Problem, line, entry->Now == State::On ? Style::Warning : Style::Danger) + 2);
			}
			else if (entry->OfProject && codeOff)
			{
				line.CutTop(gui.TextBlock("The code of this project is off: Build > Trust This Project.", line, Style::Warning) + 2);
			}

			rows.CutTop(line.Y - rows.Y + 8);
			gui.Fill({ whole.X, rows.Y - 1, whole.W, 1 }, Style::Border);
			gui.PopId();
		}

		gui.EndScroll(rows.Y - top);
	}

	void Editor::NewPluginDialog()
	{
		if (auto area = gui.BeginDialog("Dialog", 520, 214, "New Plugin"))
		{
			Rect buttons = area->CutBottom(28);

			if (dialogFresh)
			{
				dialogText.clear();
				dialogText2 = codeOff ? "Every project" : "This project";
				gui.FocusText("Name");
			}

			gui.TextField("Name", FormRow(*area, "Name"), dialogText);
			const std::string choices[] = { "This project", "Every project" };
			gui.Combo("For", FormRow(*area, "For"), dialogText2, choices);
			const bool usable = Engine::IsCodeName(dialogText);
			gui.TextBlock(!dialogError.empty() ? dialogError
					: usable				   ? std::string("Makes a small plugin that builds, with a panel, a menu entry and a tool for agents to start from.")
											   : std::string("The name is also one in C++: letters, digits and _, and no digit first."),
				{ area->X + 150, area->Y + 2, area->W - 150, 60 }, dialogError.empty() ? Style::TextDim : Style::Danger, Style::SmallSize);

			if (gui.Button("Create", buttons.CutRight(96), usable, true) || (usable && gui.KeyPressed(KeyCode::Enter)))
			{
				Defer(
					[this]
					{
						std::string error;
						const std::string name = dialogText;

						if (!plugins.Create(name, dialogText2 == "This project", error))
						{
							dialogError = error;
							return;
						}

						CloseDialog();
						ShowPanel("Plugins");
						Say("Made the plugin " + name + ".");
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

} // namespace SwimEditor
