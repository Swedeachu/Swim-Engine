#include "Editor/App/Editor.h"

#include "Editor/Core/Picture.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <ctime>
#include <functional>

// What the editor shows while no project is open: the projects, each with the last picture of
// its scene (Editor::UpdatePreview).
namespace SwimEditor
{

	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		std::string Ago(std::int64_t opened)
		{
			const std::int64_t days = (static_cast<std::int64_t>(std::time(nullptr)) - opened) / 86400;
			return days <= 0 ? std::string("Opened today") : days == 1 ? std::string("Opened yesterday") : "Opened " + std::to_string(days) + " days ago";
		}

	} // namespace

	// Textures have names like files of the project have: no drive, no colon.
	static std::string GetPreviewName(const std::string& projectFile)
	{
		return "Editor/Preview/" + std::to_string(std::hash<std::string>{}(projectFile));
	}

	const Editor::Picture* Editor::GetPreview(const std::string& projectFile)
	{
		auto& picture = previews[projectFile];

		if (!picture)
		{
			picture = std::make_shared<Picture>();
			engine.GetJobSystem()->ScheduleBlocking(
				[picture, folder = PathFromUtf8(projectFile).parent_path()]
				{
					ReadPpm(folder / "Preview.ppm", picture->Pixels); // The one somebody chose.

					if (!picture->Pixels.IsValid())
					{
						ReadPpm(folder / ".swim" / "Preview.ppm", picture->Pixels); // The last view of it in the editor.
					}

					picture->Read.store(true, std::memory_order_release);
				});
		}

		if (!picture->Read.load(std::memory_order_acquire) || !picture->Pixels.IsValid())
		{
			return nullptr;
		}

		auto& meshes = *engine.GetRenderServices().Meshes;

		if (picture->Serial != rendererSerial)
		{
			picture->Serial = rendererSerial;
			picture->Texture = meshes.RegisterTexture(GetPreviewName(projectFile), picture->Pixels.Width, picture->Pixels.Height, picture->Pixels.Rgba, true, false);
			meshes.MakeUrgent(picture->Texture);
		}

		return meshes.IsResident(picture->Texture) ? picture.get() : nullptr;
	}

	void Editor::ForgetPreviews()
	{
		for (const auto& [file, picture] : previews)
		{
			if (picture->Serial == rendererSerial && engine.GetRenderServices().HasRenderer())
			{
				engine.GetRenderServices().Meshes->UnregisterTexture(GetPreviewName(file));
			}
		}

		previews.clear();
	}

	void Editor::Launcher()
	{
		Rect area{ 0, 0, gui.GetSize().X, gui.GetSize().Y };
		gui.Fill(area, Style::Window);
		gui.GradientFill({ 0, 0, area.W, 260 }, WithAlpha(Style::AccentDeep, 0.35f), WithAlpha(Style::AccentDeep, 0.0f), false);
		gui.Fill({ 0, 0, area.W, 2 }, Style::Accent);
		gui.PushId("Launcher");
		const float width = std::min(1180.0f, area.W - 48.0f);
		area = { (area.W - width) * 0.5f, 0, width, area.H };
		area.CutTop(std::min(48.0f, area.H * 0.06f));
		Rect head = area.CutTop(56);
		gui.DrawIcon(Icon::Wave, head.CutLeft(56), Style::Accent, 44.0f);
		head.CutLeft(10);
		const Rect create = Rect(head.CutRight(140)).Center(140, 36);
		head.CutRight(10);
		const Rect open = Rect(head.CutRight(110)).Center(110, 36);
		gui.Text("Swim Engine", head, Style::TextStrong, Align::Left, 30.0f, Font::Bold);

		if (gui.Button("New Project", create, true, true))
		{
			Defer([this] { ShowDialog(Dialog::NewProject); });
		}

		if (gui.Button("Open...", open))
		{
			Defer([this] { BrowseForProject(); });
		}

		// The ones opened before, then those that lie with the engine.
		struct Card
		{
			RecentProject Project;
			bool Known = false;
			bool Missing = false;
		};

		if (launcherScanned < 0.0 || seconds - launcherScanned > 2.0)
		{
			launcherScanned = seconds;
			launcherMissing.clear();
			FindSampleProjects();

			for (const RecentProject& recent : settings.Recent)
			{
				std::error_code ignored;

				if (!std::filesystem::exists(PathFromUtf8(recent.File), ignored))
				{
					launcherMissing.push_back(recent.File);
				}
			}
		}

		std::vector<Card> cards;

		for (const RecentProject& recent : settings.Recent)
		{
			cards.push_back({ recent, true, std::find(launcherMissing.begin(), launcherMissing.end(), recent.File) != launcherMissing.end() });
		}

		for (const RecentProject& extra : launcherExtra)
		{
			const bool listed = std::any_of(cards.begin(), cards.end(),
				[&](const Card& card)
				{
					return card.Project.File == extra.File;
				});

			if (!listed)
			{
				cards.push_back({ extra });
			}
		}

		const std::size_t all = cards.size();
		std::erase_if(cards,
			[this](const Card& card)
			{
				return !launcherFilter.empty() && !Matches(card.Project.Name, launcherFilter) && !Matches(card.Project.File, launcherFilter);
			});
		area.CutTop(18);
		Rect bar = area.CutTop(32);
		const Rect search = bar.CutRight(std::min(320.0f, bar.W * 0.5f));
		gui.Text("Projects", bar, Style::TextStrong, Align::Left, 18.0f, Font::Bold);
		gui.LiveTextField("Search", search, launcherFilter, "Search projects", Icon::Search);
		area.CutTop(12);
		Rect foot = area.CutBottom(44);
		gui.Text("A project is a folder with a .swimproject file in it.", foot, Style::TextDim, Align::Left, 13.0f);

		if (cards.empty())
		{
			const Rect box = area.CutTop(150);
			gui.Box(box, Style::Bar, Style::Border, 8.0f);
			gui.Text(all > 0 ? "No project has that in its name or folder." : "No projects yet. Make a new one, or open a .swimproject file.", box, Style::Text, Align::Center, 15.0f);
		}

		constexpr float gap = 16.0f;
		const float room = area.W - 12.0f; // The scroll bar's.
		const int columns = std::max(1, static_cast<int>((room + gap) / (270.0f + gap)));
		const float side = (room - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
		const float pictureHeight = std::round(side * 9.0f / 16.0f);
		const float cardHeight = pictureHeight + 74.0f;
		const float total = std::ceil(static_cast<float>(cards.size()) / static_cast<float>(columns)) * (cardHeight + gap);
		const Rect list = gui.BeginScroll("Projects", area, total);

		for (std::size_t i = 0; i < cards.size(); ++i)
		{
			const Card& card = cards[i];
			const Rect box{ list.X + static_cast<float>(i % static_cast<std::size_t>(columns)) * (side + gap),
				list.Y + static_cast<float>(i / static_cast<std::size_t>(columns)) * (cardHeight + gap), side, cardHeight };

			if (box.Bottom() < area.Y || box.Y > area.Bottom())
			{
				continue;
			}

			gui.PushId(card.Project.File);
			bool removed = false;
			bool locate = false;
			const Rect cross{ box.Right() - 32, box.Y + 8, 24, 24 };
			const Rect find{ box.X + (side - 130.0f) * 0.5f, box.Y + pictureHeight * 0.5f + 12.0f, 130, 30 };

			if (card.Known)
			{
				removed = gui.Interact("Remove", cross).Clicked;
			}

			const Interaction it = card.Missing ? Interaction{} : gui.Interact("Open", box);
			gui.Box(box, it.Hovered ? Style::Header : Style::Bar, it.Hovered ? Style::Accent : Style::Border, 8.0f, it.Hovered ? 2.0f : 1.0f);
			const Rect picture{ box.X + 2, box.Y + 2, side - 4, pictureHeight };
			Rect text = box;
			text.CutTop(pictureHeight + 8);
			text = text.Inset(12, 0);

			if (card.Missing)
			{
				gui.Fill(picture, Style::Window, 6.0f);
				gui.DrawIcon(Icon::Warning, { picture.X, picture.Y + pictureHeight * 0.5f - 52, picture.W, 32 }, Style::Warning, 24.0f);
				gui.Text("Its folder is not there any more", { picture.X, picture.Y + pictureHeight * 0.5f - 18, picture.W, 22 }, Style::Text, Align::Center, 13.0f);
				locate = gui.Button("Find It...", find);
			}
			else if (const Picture* preview = GetPreview(card.Project.File))
			{
				gui.Image(picture, engine.GetRenderServices().Meshes->GetBindlessIndex(preview->Texture),
					static_cast<float>(preview->Pixels.Width) / static_cast<float>(preview->Pixels.Height));
			}
			else
			{
				gui.GradientFill(picture, WithAlpha(Style::AccentDeep, 0.55f), Style::Window, false);
				gui.DrawIcon(Icon::Scene, picture, Style::Accent, 44.0f);
			}

			if (card.Known && (gui.IsHovered(box) || card.Missing))
			{
				gui.Fill(cross, Hex(0x000000, 0.6f), 4.0f);
				gui.DrawIcon(Icon::Close, cross, gui.IsHovered(cross) ? Style::TextStrong : Style::TextDim, 14.0f);
				gui.Tooltip(cross, "Take it off this list. The files stay.");
			}

			gui.Text(card.Project.Name, text.CutTop(22), card.Missing ? Style::TextDim : Style::TextStrong, Align::Left, 16.0f, Font::Bold);
			const Rect folder = text.CutTop(19);
			gui.Text(PathToUtf8(PathFromUtf8(card.Project.File).parent_path()), folder, Style::TextDim, Align::Left, 12.0f);
			gui.Tooltip(folder, card.Project.File);
			gui.Text(card.Known ? Ago(card.Project.Opened) : std::string("Comes with the engine"), text.CutTop(18), Style::TextFaint, Align::Left, 12.0f);
			gui.PopId();

			if (removed)
			{
				Defer(
					[this, file = card.Project.File]
					{
						Confirm("Take this project off the list?", PathToUtf8(PathFromUtf8(file).parent_path()) + "\n\nIts files stay where they are, and Open Project brings it back.",
							"Take It Off",
							[this, file]
							{
								settings.Forget(file);
								SaveSettings();
							});
					});
			}
			else if (locate)
			{
				Defer(
					[this]
					{
						BrowseForProject();
					});
			}
			else if (it.Clicked)
			{
				Defer(
					[this, file = card.Project.File]
					{
						OpenProject(PathFromUtf8(file));
					});
			}
		}

		gui.EndScroll(total);
		gui.PopId();
	}

} // namespace SwimEditor
