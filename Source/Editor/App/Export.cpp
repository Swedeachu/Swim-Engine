#include "Editor/App/Editor.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Platform/Process.h"
#include "Engine/SwimEngine.h"

#include <spdlog/spdlog.h>

#include <iomanip>
#include <iostream>
#include <sstream>

// File > Export Game: builds the game's code, then hands the work to GameExport and shows how
// far it is.
namespace SwimEditor
{

	using Swim::Platform::KeyCode;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	std::string Editor::GetExportFolder() const
	{
		const auto kept = Swim::Platform::ReadWholeTextFile(project->GetPrivateFolder() / "Export.txt");
		std::string folder = kept ? *kept : std::string();

		while (!folder.empty() && (folder.back() == '\n' || folder.back() == '\r'))
		{
			folder.pop_back();
		}

		return folder.empty() ? PathToUtf8(project->GetFolder() / "Export") : folder;
	}

	bool Editor::StartExport(const std::string& folder)
	{
		if (!project || exporter.IsRunning() || exportWaits)
		{
			return false;
		}

		exportResult.reset();
		exportFolder = folder;

		if (folder.empty() || !PathFromUtf8(folder).is_absolute())
		{
			exportResult.emplace();
			exportResult->Problem = "Choose a folder for the game, with its whole path.";
			return false;
		}

		Swim::Platform::WriteFileAtomic(project->GetPrivateFolder() / "Export.txt", folder + "\n");

		// Exports are large and can be made again: they are not for the project's git history.
		if (std::error_code code; !std::filesystem::exists(project->GetFolder() / ".gitignore", code))
		{
			Swim::Platform::WriteFileAtomic(project->GetFolder() / ".gitignore", "/Export/\n/.swim/\n");
		}

		std::cout << "[Export] " << project->Name << " to " << folder << " ...\n";

		if (project->Module.empty())
		{
			RunExport();
			return !exportResult; // A plugin may have stopped it.
		}

		if (codeOff)
		{
			exportResult.emplace();
			exportResult->Problem = "The code of this project is off, and the game needs it. Build > Trust This Project switches it on.";
			return false;
		}

		// What is exported is what the sources say now.
		exportWaits = true;

		if (!build.IsRunning())
		{
			Build(true);
		}

		return true;
	}

	void Editor::RunExport()
	{
		const auto programs = engine.GetPlatformSystem().GetFileSystem().GetExecutableDirectory();
		ExportSettings desc;
		desc.Project = *project;
		desc.Folder = PathFromUtf8(exportFolder);
#if defined(_WIN32)
		const std::string extension = ".exe";
#else
		const std::string extension;
#endif
		// A game with C++ is one program with the engine; the others are data for the player.
		desc.Player = project->Module.empty() ? programs / ("Swim Player" + extension) : project->GetPrivateFolder() / "Binaries" / (project->Module + extension);
		desc.GameShaders = project->Module.empty() ? std::filesystem::path() : project->GetPrivateFolder() / "Binaries";
		desc.Shaders = programs / "Shaders" / "Runtime";
		desc.Fonts = engine.GetPlatformSystem().GetFileSystem().GetAssetRoot() / "Fonts";
		desc.Upscaling = programs / "Streamline";
		desc.EngineAssets = engine.GetPlatformSystem().GetFileSystem().GetAssetRoot();

		// What plugins add, before the work goes to its own thread.
		PluginExport added{ *project, {}, {}, {} };

		try
		{
			plugins.Export(added);
		}
		catch (const std::exception& error)
		{
			exportResult.emplace();
			exportResult->Problem = "A plugin stopped it. " + std::string(error.what());
			Say("Not exported: " + exportResult->Problem, LogLevel::Error);
			return;
		}

		desc.AddedAssets = std::move(added.Assets);
		desc.AddedFiles = std::move(added.Files);
		desc.Warnings = std::move(added.Warnings);

		for (const auto& type : types.GetTypes())
		{
			desc.Types[type->Name] = type->Kind == Engine::TypeCategory::Behavior;
		}

		exporter.Start(std::move(desc));
	}

	void Editor::CancelExport()
	{
		if (std::exchange(exportWaits, false))
		{
			build.Cancel();
			exportResult.emplace();
			exportResult->Cancelled = true;
		}

		exporter.Cancel();
	}

	void Editor::UpdateExport()
	{
		if (exportWaits && !build.IsRunning() && project && !buildsProgram)
		{
			Build(true); // The one that ran was for the editor alone.
		}

		if (exportWaits && !build.IsRunning())
		{
			exportWaits = false;

			if (!project || !buildResult || !buildResult->Ok)
			{
				exportResult.emplace();
				exportResult->Cancelled = buildResult && buildResult->Cancelled;
				exportResult->Problem = exportResult->Cancelled ? "" : "The game code could not be built, so nothing was exported. The console has the compiler's errors.";
				Say(exportResult->Cancelled ? "The export was cancelled." : exportResult->Problem, exportResult->Cancelled ? LogLevel::Warning : LogLevel::Error);
				return;
			}

			RunExport();
		}

		auto result = exporter.TakeResult();

		if (!result)
		{
			return;
		}

		exportResult = std::move(*result);

		if (exportResult->Cancelled)
		{
			Say("The export was cancelled. What an earlier one wrote is as it was.", LogLevel::Warning);
			return;
		}

		if (!exportResult->Ok)
		{
			Say("Not exported: " + exportResult->Problem, LogLevel::Error);
			return;
		}

		for (const std::string& warning : exportResult->Warnings)
		{
			spdlog::default_logger()->warn("[Export] {}", warning);
		}

		std::ostringstream text;
		text << "Exported to " << exportFolder << ": " << exportResult->Scenes << (exportResult->Scenes == 1 ? " scene, " : " scenes, ") << exportResult->Assets
			 << (exportResult->Assets == 1 ? " asset, " : " assets, ") << std::fixed << std::setprecision(1) << static_cast<double>(exportResult->Bytes) / 1048576.0
			 << " MB in " << exportResult->Seconds << " s.";
		Say(text.str());
	}

	void Editor::ExportDialog()
	{
		const bool busy = exporter.IsRunning() || exportWaits;
		const float extra = exportResult && !exportResult->Warnings.empty() ? 70.0f : 0.0f;

		if (auto area = gui.BeginDialog("Dialog", 620, 300 + extra, "Export Game"))
		{
			Rect buttons = area->CutBottom(28);

			if (dialogFresh)
			{
				dialogText = GetExportFolder();
			}

			gui.Text(project->Name, FormRow(*area, "Game"), Style::Text);
			gui.Text(project->StartupScene.empty() ? "None: Project Settings sets it" : project->StartupScene, FormRow(*area, "Starts with"),
				project->StartupScene.empty() ? Style::Danger : Style::Text);
			Rect row = FormRow(*area, "Folder");

			if (busy)
			{
				gui.Text(dialogText, row, Style::Text);
			}
			else
			{
				const Rect browse = row.CutRight(84);
				row.CutRight(6);
				gui.TextField("Folder", row, dialogText);

				if (gui.Button("Browse...", browse))
				{
					engine.GetPlatformSystem().GetWindowSystem().ShowOpenFolderDialog(engine.GetWindow(), PathFromUtf8(dialogText),
						[this](std::optional<std::filesystem::path> chosen)
						{
							if (chosen && dialog == Dialog::Export)
							{
								dialogText = PathToUtf8(*chosen);
							}
						});
				}
			}

			area->CutTop(6);

			if (busy)
			{
				const float part = exportWaits ? 0.0f : exporter.GetProgress();
				gui.Text(exportWaits ? "Building the game code: " + build.GetStep() : exporter.GetStep(), area->CutTop(22), Style::Text);
				const Rect bar = area->CutTop(8);
				gui.Fill(bar, Style::Field, 4.0f);
				gui.Fill({ bar.X, bar.Y, std::max(8.0f, bar.W * part), bar.H }, Style::Accent, 4.0f);
			}
			else if (exportResult)
			{
				const auto& result = *exportResult;
				std::string text;

				if (result.Ok)
				{
					std::ostringstream line;
					line << result.Scenes << (result.Scenes == 1 ? " scene and " : " scenes and ") << result.Assets << (result.Assets == 1 ? " asset, " : " assets, ") << std::fixed
						 << std::setprecision(1) << static_cast<double>(result.Bytes) / 1048576.0 << " MB. The folder can be copied to another computer as it is.";
					text = "Done. " + line.str();

					if (!result.Unused.empty())
					{
						text += "\n" + std::to_string(result.Unused.size()) + (result.Unused.size() == 1 ? " file" : " files") + " under Assets no scene uses stayed behind, such as " +
							result.Unused.front() + ". If game code opens it by name, add it under \"Always export\" in the Project Settings.";
					}
				}
				else
				{
					text = result.Cancelled ? std::string("Cancelled. What an earlier export wrote is as it was.") : result.Problem;
				}

				area->CutTop(gui.TextBlock(text, *area, result.Ok || result.Cancelled ? Style::Text : Style::Danger) + 8);

				for (std::size_t i = 0; i < result.Warnings.size() && i < 3; ++i)
				{
					Rect line = area->CutTop(20);
					gui.DrawIcon(Icon::Warning, line.CutLeft(18), Style::Warning, 14.0f);
					gui.Text(i == 2 && result.Warnings.size() > 3 ? std::to_string(result.Warnings.size() - 2) + " more warnings are in the console" : result.Warnings[i], line,
						Style::Warning, Align::Left, Style::SmallSize);
				}
			}
			else
			{
				gui.TextBlock("Makes a folder with the finished game: its program, its code, the scenes and only the assets they use. It has no editor in it. "
							  "Files in that folder which no export wrote are never touched.",
					*area, Style::TextDim);
			}

			if (busy)
			{
				if (gui.Button("Cancel", buttons.CutRight(84)))
				{
					Defer([this] { CancelExport(); });
				}

				buttons.CutRight(8);

				if (gui.Button("Hide", buttons.CutRight(84)))
				{
					Defer([this] { CloseDialog(); });
				}
			}
			else
			{
				if (gui.Button("Export", buttons.CutRight(96), !dialogText.empty(), true) ||
					(!exportResult && !dialogText.empty() && gui.KeyPressed(KeyCode::Enter)))
				{
					Defer(
						[this, folder = dialogText]
						{
							if (session.IsDirty() && !Save())
							{
								return; // Files are exported, not what is only on the screen.
							}

							StartExport(folder);
						});
				}

				buttons.CutRight(8);

				if (gui.Button("Close", buttons.CutRight(84)))
				{
					Defer([this] { CloseDialog(); });
				}

				if (exportResult && exportResult->Ok)
				{
					if (gui.Button("Open Folder", buttons.CutLeft(110)))
					{
						Defer(
							[this]
							{
								std::string error;

								if (!Swim::Platform::OpenWithSystem(exportFolder, &error))
								{
									Say("The folder could not be opened: " + error, LogLevel::Error);
								}
							});
					}

					buttons.CutLeft(8);

					if (gui.Button("Run Game", buttons.CutLeft(100)))
					{
						Defer(
							[this, program = PathToUtf8(exportResult->Program)]
							{
								std::string error;

								if (!Swim::Platform::StartProcess(std::array{ program }, &error))
								{
									Say("The game could not be started: " + error, LogLevel::Error);
								}
							});
					}
				}

				if (session.IsDirty())
				{
					buttons.CutLeft(8);
					gui.Text("The scene is saved first.", buttons, Style::TextFaint, Align::Left, Style::SmallSize);
				}
			}

			gui.EndDialog();
		}
	}

} // namespace SwimEditor
