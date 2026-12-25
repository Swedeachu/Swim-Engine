#include "Engine/Runtime/ThemedPause.h"

#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Runtime/Volumes.h"

#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace Engine
{

	namespace
	{

		using namespace Swim::UI;
		using Swim::Platform::GamepadAxis;
		using Swim::Platform::GamepadButton;
		using Swim::Platform::KeyCode;

		constexpr float Left = 120.0f;	 // The page's left margin (reference 1080 high).
		constexpr float RowWidth = 780.0f;
		constexpr float RowHeight = 56.0f;
		constexpr float RowGap = 4.0f;
		constexpr float DetailHeight = 116.0f; // The description's box where it sits under the rows.
		constexpr float SideWidth = 520.0f;
		constexpr float TrackWidth = 230.0f;

		std::string Spaced(const std::string& text, bool spaced)
		{
			if (!spaced)
			{
				return text;
			}

			std::string out;

			for (std::size_t i = 0; i < text.size(); ++i)
			{
				out += text[i];

				if (i + 1 < text.size())
				{
					out += text[i] == ' ' ? "  " : " ";
				}
			}

			return out;
		}

		UiStyle Pin(float ax, float ay, float px, float py, float ox, float oy)
		{
			UiStyle style;
			style.Absolute = true;
			style.AnchorMin = style.AnchorMax = { ax, ay };
			style.Pivot = { px, py };
			style.Offset = { ox, oy };
			return style;
		}

		std::string Percent(float value)
		{
			char text[16];
			std::snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 100.0f)));
			return text;
		}

		double Now()
		{
			return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

	} // namespace

#ifdef _MSC_VER
#define SWIM_NOINLINE __declspec(noinline)
#else
#define SWIM_NOINLINE __attribute__((noinline))
#endif

	PausePage MakeAudioPage(Engine::Scene& scene, std::string name)
	{
		PausePage page;
		page.Name = std::move(name);
		Engine::Scene* at = &scene;
		PauseRow master;
		master.Type = PauseRow::Kind::Slider;
		master.Label = "Master volume";
		master.Detail = "Everything at once. Kept between runs, and shared by every demo.";
		master.Get = [at]
		{
			const auto* audio = at->GetAudio();
			return audio ? audio->GetBusVolume(Engine::AudioBus::Master) : 0.5f;
		};
		master.Set = [at](float value) { SetMasterVolume(*at, value); };
		page.Rows.push_back(std::move(master));

		const struct
		{
			VolumeGroup Group;
			const char* Label;
			const char* Detail;
		} groups[] = {
			{ VolumeGroup::Music, "Music", "The score and the radio." },
			{ VolumeGroup::Effects, "Effects", "Hits, engines, gadgets, footsteps and everything else in the world." },
			{ VolumeGroup::Ambience, "Ambience", "Wind, the city, crowds and weather." },
			{ VolumeGroup::Interface, "Interface", "Menu ticks and on-screen alerts." },
		};

		for (const auto& group : groups)
		{
			PauseRow row;
			row.Type = PauseRow::Kind::Slider;
			row.Label = group.Label;
			row.Detail = group.Detail;
			row.Get = [at, g = group.Group] { return GetGroupVolume(*at, g); };
			row.Set = [at, g = group.Group](float value) { SetGroupVolume(*at, g, value); };
			page.Rows.push_back(std::move(row));
		}

		return page;
	}

	UiNodeId ThemedPause::MakeLabel(UiNodeId parent, const PauseTheme::Fonts& fonts, const std::string& text, float size, std::uint32_t colour,
		const UiStyle* base)
	{
		// The style is built here, not as a by-value default argument: MSVC's optimised build
		// copied such a temporary with an aligned load from a misaligned stack slot (a crash).
		UiStyle style;

		if (base)
		{
			style = *base;
		}

		style.TextColor = UiSrgbHex(colour);
		const auto node = CreateLabel(*document, parent, fonts, text, size, style);
		document->SetText(node, fonts, text, size, theme.Text);
		return node;
	}

	void ThemedPause::SetLabel(UiNodeId node, const PauseTheme::Fonts& fonts, const std::string& text, float size)
	{
		if (document && document->Contains(node) && fonts && document->GetText(node) != text)
		{
			document->SetText(node, fonts, text, size, theme.Text);
		}
	}

	void ThemedPause::SetColour(UiNodeId node, std::uint32_t colour, float alpha)
	{
		if (!document || !document->Contains(node))
		{
			return;
		}

		auto style = document->GetStyle(node);
		const UiColor want = UiSrgbHex(colour, alpha);

		if (style.TextColor.R != want.R || style.TextColor.G != want.G || style.TextColor.B != want.B || style.TextColor.A != want.A)
		{
			style.TextColor = want;
			document->SetStyle(node, style);
		}
	}

	SWIM_NOINLINE ThemedPause::RowNodes ThemedPause::MakeRow(UiNodeId column, int p, int r)
	{
		const PauseRow& data = pages[p].Rows[r];
		RowNodes nodesForRow;
		UiStyle box;
		box.Flow = UiFlow::Row;
		box.AlignItems = UiAlign::Center;
		// A long page closes its rows up, and sets them smaller, so that the last still sits above the
		// key legend (and the description, where that is under the rows).
		const float height = pages[p].RowHeight > 0.0f ? pages[p].RowHeight - RowGap : std::min(RowHeight, std::floor(Room() / static_cast<float>(pages[p].Rows.size())) - RowGap);
		const float rowSize = std::min(theme.RowSize, height * 0.62f);
		box.Height = UiLength::Pixels(data.Type == PauseRow::Kind::Info ? std::min(RowHeight * 0.78f, height) : height);
		box.Width = UiLength::Pixels(RowWidth - theme.Lean * static_cast<float>(r));
		box.Margin = { theme.Lean * static_cast<float>(r), 0, 0, 0 };
		box.Padding = { 26, 0, 18, 0 };
		box.Gap = 14.0f;
		const bool heading = data.Type == PauseRow::Kind::Header;
		box.HitTest = !heading;
		box.TransitionSeconds = 0.08f;

		if (heading)
		{
			box.Padding = { 0, 0, 0, 6 };
			box.AlignItems = UiAlign::End;
		}

		nodesForRow.TextSize = rowSize;
		nodesForRow.Box = CreateStyledNode(*document, column, box);

		// Anchors measure from the content box, so pull the mark back over the left padding:
		// it sits on the row's edge with a clear gap before the label.
		UiStyle mark = Pin(0, 0, 0, 0, -26.0f, 0);
		mark.AnchorMax = { 0, 1 };
		mark.Width = UiLength::Pixels(5.0f);
		mark.Background = UiSrgbHex(theme.Accent);
		mark.BackgroundEnd = UiSrgbHex(theme.Accent2);
		mark.Gradient = UiGradient::Vertical;
		mark.Visible = false;
		nodesForRow.Mark = CreateStyledNode(*document, nodesForRow.Box, mark);

		UiStyle grow;
		grow.Grow = 1.0f;

		if (heading)
		{
			nodesForRow.Label = MakeLabel(nodesForRow.Box, theme.Label, data.Label, rowSize * 0.85f, theme.Accent, &grow);
			return nodesForRow;
		}

		const bool info = data.Type == PauseRow::Kind::Info;
		nodesForRow.Label = MakeLabel(nodesForRow.Box, info ? theme.Small : theme.Label,
			info ? data.Label : Spaced(data.Label, false), info ? rowSize * 0.85f : rowSize, info ? theme.Muted : theme.Body, &grow);

		if (data.Type == PauseRow::Kind::Slider)
		{
			nodesForRow.Less = MakeLabel(nodesForRow.Box, theme.Label, "<", rowSize, theme.Muted);

			if (data.Choice)
			{
				UiStyle name;
				name.Width = UiLength::Pixels(TrackWidth);
				name.TextAlign = Swim::Text::TextAlign::Center;
				nodesForRow.Value = MakeLabel(nodesForRow.Box, theme.Small, " ", rowSize * 0.85f, theme.Body, &name);
			}

			UiStyle track;
			track.Width = UiLength::Pixels(TrackWidth);
			track.Height = UiLength::Pixels(8.0f);
			track.Background = UiSrgbHex(theme.Muted, 0.35f);
			track.HitTest = true;
			track.Visible = !data.Choice;
			nodesForRow.Track = CreateStyledNode(*document, nodesForRow.Box, track);
			UiStyle fill;
			fill.Height = UiLength::Percent(1.0f);
			fill.Width = UiLength::Pixels(0.0f);
			fill.Background = UiSrgbHex(theme.Accent2);
			fill.BackgroundEnd = UiSrgbHex(theme.Accent);
			fill.Gradient = UiGradient::Horizontal;
			nodesForRow.Fill = CreateStyledNode(*document, nodesForRow.Track, fill);
			nodesForRow.More = MakeLabel(nodesForRow.Box, theme.Label, ">", rowSize, theme.Muted);
			UiStyle number;
			number.Width = UiLength::Pixels(data.Format ? 220.0f : 74.0f);
			number.TextAlign = Swim::Text::TextAlign::End;
			// Behind a choice it only keeps the arrows in line with the sliders'.
			const UiNodeId figure = MakeLabel(nodesForRow.Box, theme.Small, " ", rowSize * 0.85f, theme.Body, &number);
			nodesForRow.Value = data.Choice ? nodesForRow.Value : figure;
			document->On(nodesForRow.Track, UiEventKind::Click,
				[this, p, r, track = nodesForRow.Track](const UiEvent& event)
				{
					const UiRect bounds = document->GetBounds(track);

					if (bounds.Width > 0.0f)
					{
						clickPage = p;
						clickRow = r;
						clickChange = 1000 + static_cast<int>(std::lround(std::clamp((event.Position.X - bounds.X) / bounds.Width, 0.0f, 1.0f) * 100.0f));
					}
				});
			document->On(nodesForRow.Less, UiEventKind::Click,
				[this, p, r](const UiEvent&)
				{
					clickPage = p;
					clickRow = r;
					clickChange = -1;
				});
			document->On(nodesForRow.More, UiEventKind::Click,
				[this, p, r](const UiEvent&)
				{
					clickPage = p;
					clickRow = r;
					clickChange = 1;
				});
			auto lessStyle = document->GetStyle(nodesForRow.Less);
			lessStyle.HitTest = true;
			document->SetStyle(nodesForRow.Less, lessStyle);
			auto moreStyle = document->GetStyle(nodesForRow.More);
			moreStyle.HitTest = true;
			document->SetStyle(nodesForRow.More, moreStyle);
		}
		else if (data.Type == PauseRow::Kind::Toggle)
		{
			UiStyle value;
			value.Width = UiLength::Pixels(110.0f);
			value.TextAlign = Swim::Text::TextAlign::End;
			nodesForRow.Value = MakeLabel(nodesForRow.Box, theme.Label, " ", rowSize * 0.9f, theme.Body, &value);
		}
		else if (data.Text || (info && !data.Detail.empty()))
		{
			nodesForRow.Value = MakeLabel(nodesForRow.Box, theme.Small, data.Text ? std::string(" ") : data.Detail, rowSize * 0.85f, theme.Body);
		}

		document->On(nodesForRow.Box, UiEventKind::Enter,
			[this, r](const UiEvent&)
			{
				hoverRow = r;
			});
		document->On(nodesForRow.Box, UiEventKind::Click,
			[this, p, r](const UiEvent&)
			{
				if (clickChange == 0)
				{
					clickPage = p;
					clickRow = r;
				}
			});
		return nodesForRow;
	}

	void ThemedPause::Build(Engine::Scene& scene, PauseTheme value, std::vector<PausePage> list)
	{
		Reset();
		theme = std::move(value);
		pages = std::move(list);
		owner = &scene;
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui || pages.empty())
		{
			return;
		}

		auto& ui = *render->Ui;
		theme.Display = theme.Display ? theme.Display : ui.GetBoldFonts();
		theme.Label = theme.Label ? theme.Label : ui.GetBoldFonts();
		theme.Small = theme.Small ? theme.Small : ui.GetFonts();
		document = ui.CreateDocument();

		UiStyle screen;
		screen.Width = screen.Height = UiLength::Percent(1.0f);
		screen.Flow = UiFlow::Overlay;
		screen.HitTest = true; // Nothing behind it is clickable.

		if (theme.ShowBackdrop)
		{
			screen.Background = UiSrgbHex(theme.Backdrop, std::min(1.0f, theme.BackdropAlpha + 0.35f));
			screen.BackgroundEnd = UiSrgbHex(theme.Backdrop, theme.BackdropAlpha * 0.6f);
			screen.Gradient = UiGradient::Horizontal;
		}

		const auto root = CreateStyledNode(*document, document->GetRoot(), screen);

		// A wash behind the rows that fades out to the right, and a thin accent edge.
		UiStyle wash = Pin(0, 0, 0, 0, 0, 0);
		wash.AnchorMax = { 0, 1 };
		// Even behind the rows (the values at their right end have to read over a bright scene).
		wash.Width = UiLength::Pixels(Left + RowWidth);
		wash.Background = UiSrgbHex(theme.Panel, 0.8f);
		CreateStyledNode(*document, root, wash);
		wash.Offset.X = Left + RowWidth;
		wash.Width = UiLength::Pixels(320.0f);
		wash.BackgroundEnd = UiSrgbHex(theme.Panel, 0.0f);
		wash.Gradient = UiGradient::Horizontal;
		CreateStyledNode(*document, root, wash);

		UiStyle edge = Pin(0, 0, 0, 0, Left - 34.0f, 90.0f);
		edge.AnchorMax = { 0, 1 };
		edge.Offset = { Left - 34.0f, 0 };
		edge.Margin = { 0, 90.0f, 0, 90.0f };
		edge.Width = UiLength::Pixels(3.0f);
		edge.Background = UiSrgbHex(theme.Accent, 0.0f);
		edge.BackgroundEnd = UiSrgbHex(theme.Accent2, 0.9f);
		edge.Gradient = UiGradient::Vertical;
		CreateStyledNode(*document, root, edge);

		// The header.
		UiStyle header = Pin(0, 0, 0, 0, Left, 70.0f);
		header.Gap = 2.0f;
		const auto head = CreateStyledNode(*document, root, header);
		MakeLabel(head, theme.Small, Spaced(theme.Kicker, theme.Spaced), 22.0f, theme.Accent);
		MakeLabel(head, theme.Display, theme.Title, theme.TitleSize, theme.Highlight);

		if (!theme.Subtitle.empty())
		{
			MakeLabel(head, theme.Small, theme.Subtitle, 22.0f, theme.Muted);
		}

		// The tabs.
		UiStyle tabs = Pin(0, 0, 0, 1, Left, theme.RowsTop - 22.0f);
		tabs.Flow = UiFlow::Row;
		tabs.Gap = 38.0f;
		const auto tabRow = CreateStyledNode(*document, root, tabs);

		// The side panel.
		UiStyle side = theme.SidePanel ? Pin(1, 0, 1, 0, -120.0f, theme.RowsTop) : Pin(0, 1, 0, 1, Left, -90.0f);
		const float sideWidth = theme.SidePanel ? SideWidth : RowWidth;
		side.Width = UiLength::Pixels(sideWidth);
		side.Gap = theme.SidePanel ? 14.0f : 0.0f;
		side.Padding = theme.SidePanel ? UiEdges{ 28, 24, 28, 26 } : UiEdges{ 26, 14, 26, 14 };
		side.Background = UiSrgbHex(theme.Panel, 0.78f);
		side.BorderWidth = 1.0f;
		side.BorderColor = UiSrgbHex(theme.Accent, 0.28f);

		if (!theme.SidePanel)
		{
			side.Height = UiLength::Pixels(DetailHeight); // The rows end above it (MakeRow).
			side.Justify = UiJustify::Center;
		}

		const auto sideBox = CreateStyledNode(*document, root, side);

		if (theme.SidePanel)
		{
			UiStyle bar;
			bar.Width = UiLength::Pixels(64.0f);
			bar.Height = UiLength::Pixels(3.0f);
			bar.Background = UiSrgbHex(theme.Accent);
			bar.BackgroundEnd = UiSrgbHex(theme.Accent2);
			bar.Gradient = UiGradient::Horizontal;
			CreateStyledNode(*document, sideBox, bar);
			detailTitle = MakeLabel(sideBox, theme.Label, " ", 30.0f, theme.Highlight);
		}
		else
		{
			detailTitle = {}; // The highlighted row says it.
		}

		UiStyle wrap;
		wrap.Width = UiLength::Pixels(sideWidth - side.Padding.Left - side.Padding.Right);
		wrap.TextWrap = Swim::Text::TextWrap::Word;
		wrap.LineSpacing = 1.15f;
		detailText = MakeLabel(sideBox, theme.Small, " ", theme.SidePanel ? 22.0f : 20.0f, theme.Body, &wrap);

		// The key legend.
		const UiStyle foot = Pin(0, 1, 0, 1, Left, -56.0f);
		legend = MakeLabel(root, theme.Small, " ", 20.0f, theme.Muted, &foot);

		for (int p = 0; p < static_cast<int>(pages.size()); ++p)
		{
			PageNodes pageNodes;
			UiStyle tab;
			tab.Gap = 7.0f;
			tab.HitTest = true;
			pageNodes.Tab = CreateStyledNode(*document, tabRow, tab);
			pageNodes.TabLabel = MakeLabel(pageNodes.Tab, theme.Label, Spaced(pages[p].Name, theme.Spaced), 24.0f, theme.Muted);
			UiStyle tabBar;
			tabBar.Height = UiLength::Pixels(3.0f);
			tabBar.Background = UiSrgbHex(theme.Accent);
			tabBar.BackgroundEnd = UiSrgbHex(theme.Accent2);
			tabBar.Gradient = UiGradient::Horizontal;
			tabBar.Visible = false;
			pageNodes.TabBar = CreateStyledNode(*document, pageNodes.Tab, tabBar);
			document->OnClick(pageNodes.Tab,
				[this, p]
				{
					clickPage = p;
					clickRow = -1;
				});

			UiStyle column = Pin(0, 0, 0, 0, Left, theme.RowsTop);
			column.Width = UiLength::Pixels(RowWidth);
			column.Gap = RowGap;
			column.Visible = false;

			if (pages[p].RowHeight > 0.0f)
			{
				column.Height = UiLength::Pixels(Room());
				column.Clip = true;
			}

			pageNodes.Column = CreateStyledNode(*document, root, column);

			for (int r = 0; r < static_cast<int>(pages[p].Rows.size()); ++r)
			{
				pageNodes.Rows.push_back(MakeRow(pageNodes.Column, p, r));
			}

			nodes.push_back(std::move(pageNodes));
		}

		// The entity holds a canvas only while it is up (as the engine's pause menu does).
		canvas = scene.CreateEntity("Themed pause");
		page = 0;
		row = -1;
		Select(0, 0, false);
	}

	void ThemedPause::Reset()
	{
		document.reset();
		nodes.clear();
		canvas = entt::null;
		owner = nullptr;
		clickPage = clickRow = -1;
		clickChange = 0;
		hoverRow = -1;
		open = pausedHere = seenPaused = false;
	}

	int ThemedPause::Next(int pageIndex, int from, int direction) const
	{
		const auto& rows = pages[static_cast<std::size_t>(pageIndex)].Rows;
		const int count = static_cast<int>(rows.size());
		int at = from;

		for (int tries = 0; tries < count; ++tries)
		{
			at = (at + direction + count) % count;

			if (rows[static_cast<std::size_t>(at)].Type != PauseRow::Kind::Header)
			{
				return at;
			}
		}

		return from;
	}

	float ThemedPause::Room() const { return 1080.0f - theme.RowsTop - (theme.SidePanel ? 90.0f : 90.0f + DetailHeight + 14.0f); }

	void ThemedPause::Scroll(int pageIndex, float to)
	{
		const PausePage& data = pages[static_cast<std::size_t>(pageIndex)];
		PageNodes& n = nodes[static_cast<std::size_t>(pageIndex)];
		const float content = data.RowHeight * static_cast<float>(data.Rows.size());
		n.Scroll = std::clamp(to, 0.0f, std::max(0.0f, content - Room()));
		document->SetScroll(n.Column, { 0.0f, n.Scroll });
	}

	void ThemedPause::Select(int pageIndex, int rowIndex, bool sound)
	{
		if (pages.empty() || nodes.size() != pages.size())
		{
			return;
		}

		pageIndex = (pageIndex % static_cast<int>(pages.size()) + static_cast<int>(pages.size())) % static_cast<int>(pages.size());
		const auto& rows = pages[pageIndex].Rows;
		const int count = static_cast<int>(rows.size());
		rowIndex = count > 0 ? std::clamp(rowIndex, 0, count - 1) : 0;

		if (count > 0 && rows[static_cast<std::size_t>(rowIndex)].Type == PauseRow::Kind::Header)
		{
			rowIndex = Next(pageIndex, rowIndex, 1);
		}

		const bool changed = pageIndex != page || rowIndex != row;

		if (pageIndex != page || row < 0)
		{
			for (int p = 0; p < static_cast<int>(nodes.size()); ++p)
			{
				auto column = document->GetStyle(nodes[p].Column);
				column.Visible = p == pageIndex;
				document->SetStyle(nodes[p].Column, column);
				auto tabBar = document->GetStyle(nodes[p].TabBar);
				tabBar.Visible = p == pageIndex;
				document->SetStyle(nodes[p].TabBar, tabBar);
			}
		}

		page = pageIndex;
		row = rowIndex;

		if (const float each = pages[page].RowHeight; each > 0.0f)
		{
			// The picked row in view, with the heading over it and one more below.
			const float top = static_cast<float>(row) * each;
			const float now = nodes[page].Scroll;
			Scroll(page, std::clamp(now, top + 2.0f * each - Room(), std::max(top - each, 0.0f)));
		}

		Refresh();

		if (changed)
		{
			if (sound && OnSound)
			{
				OnSound(false);
			}

			if (OnHighlight)
			{
				OnHighlight(page, row);
			}
		}
	}

	PausePage MakeGraphicsPage(GameGraphics::Game& game, std::string name)
	{
		PausePage page;
		page.Name = std::move(name);
		const auto& options = GameGraphics::Options(game);

		for (int i = 0; i < static_cast<int>(options.size()); ++i)
		{
			const auto& option = options[static_cast<std::size_t>(i)];
			const float last = static_cast<float>(option.Count - 1);
			PauseRow row;
			row.Type = PauseRow::Kind::Slider;
			row.Label = option.Label;
			row.Detail = option.Detail;
			row.Step = 1.0f / last;
			row.Get = [&option, last] { return static_cast<float>(option.Get()) / last; };
			row.Set = [&option, last](float value) { option.Set(static_cast<int>(value * last + 0.5f)); };
			row.Format = [&option, last](float value) { return option.Name(static_cast<int>(value * last + 0.5f)); };
			page.Rows.push_back(std::move(row));
		}

		return page;
	}

	void ThemedPause::Refresh()
	{
		if (!document || nodes.size() != pages.size())
		{
			return;
		}

		for (int p = 0; p < static_cast<int>(nodes.size()); ++p)
		{
			SetColour(nodes[p].TabLabel, p == page ? theme.Highlight : theme.Muted);
		}

		const auto& rows = pages[page].Rows;
		auto& rowNodes = nodes[page].Rows;

		for (int r = 0; r < static_cast<int>(rows.size()); ++r)
		{
			const PauseRow& data = rows[r];
			const RowNodes& n = rowNodes[r];

			if (data.Type == PauseRow::Kind::Header)
			{
				continue;
			}

			const bool picked = r == row;
			const bool info = data.Type == PauseRow::Kind::Info;
			auto box = document->GetStyle(n.Box);
			const UiColor from = picked ? UiSrgbHex(theme.Accent, info ? 0.10f : 0.26f) : UiSrgbHex(theme.Panel, 0.0f);
			const UiColor to = picked ? UiSrgbHex(theme.Accent, info ? 0.0f : 0.07f) : UiSrgbHex(theme.Panel, 0.0f);

			if (box.Background.A != from.A || box.Background.R != from.R)
			{
				box.Background = from;
				box.BackgroundEnd = to;
				box.Gradient = UiGradient::Horizontal;
				document->SetStyle(n.Box, box);
			}

			auto mark = document->GetStyle(n.Mark);

			if (mark.Visible != picked)
			{
				mark.Visible = picked;
				document->SetStyle(n.Mark, mark);
			}

			SetColour(n.Label, info ? (picked ? theme.Body : theme.Muted) : (picked ? theme.Highlight : theme.Body));

			if (data.Type == PauseRow::Kind::Slider && data.Get)
			{
				const float value = std::clamp(data.Get(), 0.0f, 1.0f);
				auto fill = document->GetStyle(n.Fill);
				const float width = std::round(TrackWidth * value);

				if (fill.Width.Value != width)
				{
					fill.Width = UiLength::Pixels(width);
					document->SetStyle(n.Fill, fill);
				}

				SetLabel(n.Value, theme.Small, data.Format ? data.Format(value) : Percent(value), n.TextSize * 0.85f);
				SetColour(n.Less, picked ? theme.Accent : theme.Muted, picked ? 1.0f : 0.5f);
				SetColour(n.More, picked ? theme.Accent : theme.Muted, picked ? 1.0f : 0.5f);
				SetColour(n.Value, picked ? theme.Highlight : theme.Body);
			}
			else if (data.Text)
			{
				std::string text = data.Text();
				SetLabel(n.Value, theme.Small, text.empty() ? std::string(" ") : text, n.TextSize * 0.85f);
				SetColour(n.Value, picked ? theme.Accent : theme.Body);
			}
			else if (data.Type == PauseRow::Kind::Toggle && data.Get)
			{
				const bool on = data.Get() > 0.5f;
				SetLabel(n.Value, theme.Label, on ? "ON" : "OFF", n.TextSize * 0.9f);
				SetColour(n.Value, on ? theme.Accent : theme.Muted);
			}
		}

		const PauseRow* data = rows.empty() ? nullptr : &rows[row];

		if (theme.SidePanel)
		{
			SetLabel(detailTitle, theme.Label, data ? (data->Type == PauseRow::Kind::Info ? pages[page].Name : data->Label) : pages[page].Name, 30.0f);
		}

		SetLabel(detailText, theme.Small, data && data->Type != PauseRow::Kind::Info && !data->Detail.empty() ? data->Detail : " ", theme.SidePanel ? 22.0f : 20.0f);

		std::string keys;

		if (gamepad)
		{
			keys = "D-PAD  SELECT      LB / RB  SECTION      A  CONFIRM      B  RESUME";

			if (data && data->Type == PauseRow::Kind::Slider)
			{
				keys = "D-PAD  SELECT      LEFT / RIGHT  ADJUST      LB / RB  SECTION      B  RESUME";
			}
		}
		else
		{
			keys = "W S  SELECT      Q E  SECTION      ENTER  CONFIRM      ESC  RESUME";

			if (data && data->Type == PauseRow::Kind::Slider)
			{
				keys = "W S  SELECT      A D  ADJUST      Q E  SECTION      ESC  RESUME";
			}
		}

		SetLabel(legend, theme.Small, keys, 20.0f);
	}

	void ThemedPause::Change(int direction)
	{
		if (pages.empty() || pages[page].Rows.empty())
		{
			return;
		}

		PauseRow& data = pages[page].Rows[row];

		if (data.Type == PauseRow::Kind::Slider && data.Get && data.Set)
		{
			const float now = data.Get();
			const float next = direction >= 1000 ? (direction - 1000) / 100.0f : std::clamp(now + data.Step * static_cast<float>(direction), 0.0f, 1.0f);

			if (next != now)
			{
				data.Set(next);

				if (OnSound)
				{
					OnSound(false);
				}
			}
		}
		else if (data.Type == PauseRow::Kind::Toggle && data.Get && data.Set)
		{
			data.Set(data.Get() > 0.5f ? 0.0f : 1.0f);

			if (OnSound)
			{
				OnSound(false);
			}
		}
		else if (direction > -1000 && direction < 1000)
		{
			Select(page + (direction > 0 ? 1 : -1), 0, true);
			return;
		}

		Refresh();
	}

	void ThemedPause::Activate()
	{
		if (pages.empty() || pages[page].Rows.empty())
		{
			return;
		}

		PauseRow& data = pages[page].Rows[row];

		if (data.Type == PauseRow::Kind::Toggle)
		{
			Change(1);
			return;
		}

		if (data.Type == PauseRow::Kind::Button && data.Press)
		{
			if (OnSound)
			{
				OnSound(true);
			}

			auto press = data.Press; // It may rebuild or close this screen.
			press();
		}
	}

	void ThemedPause::SetOpen(Engine::Scene& scene, bool value)
	{
		open = value;
		seenPaused = false;
		clickPage = clickRow = -1;
		clickChange = 0;

		if (auto& registry = scene.GetRegistry(); registry.valid(canvas))
		{
			if (value && document)
			{
				Engine::UiCanvas component;
				component.Document = document;
				component.BlocksPointer = true;
				component.Order = 1000;
				component.ReferenceHeight = 1080.0f;
				component.ReferenceWidth = theme.SidePanel ? 1600.0f : 1240.0f; // What its columns take.
				registry.emplace_or_replace<Engine::UiCanvas>(canvas, std::move(component));
			}
			else
			{
				registry.remove<Engine::UiCanvas>(canvas);
			}
		}

		if (document)
		{
			document->Focus({});
		}

		if (const auto* input = scene.GetInputSystem())
		{
			// What is held now is not a fresh press for the screen.
			padWas = {
				input->IsAnyGamepadButtonDown(GamepadButton::DpadUp),
				input->IsAnyGamepadButtonDown(GamepadButton::DpadDown),
				input->IsAnyGamepadButtonDown(GamepadButton::DpadLeft),
				input->IsAnyGamepadButtonDown(GamepadButton::DpadRight),
				input->IsAnyGamepadButtonDown(GamepadButton::South),
				input->IsAnyGamepadButtonDown(GamepadButton::East),
				input->IsAnyGamepadButtonDown(GamepadButton::Start),
				input->IsAnyGamepadButtonDown(GamepadButton::LeftShoulder),
				input->IsAnyGamepadButtonDown(GamepadButton::RightShoulder),
				input->GetAnyGamepadAxis(GamepadAxis::LeftY) < -0.5f,
				input->GetAnyGamepadAxis(GamepadAxis::LeftY) > 0.5f,
				std::abs(input->GetAnyGamepadAxis(GamepadAxis::LeftX)) > 0.5f,
			};
		}

		held = 0;

		if (value)
		{
			Select(0, 0, false);

			if (theme.PauseSimulation)
			{
				pausedHere = scene.GetExecutionState() == Engine::EngineState::Playing;

				if (pausedHere)
				{
					scene.DispatchCommand("pause");
				}
			}
			else
			{
				pausedHere = false;
			}
		}
	}

	void ThemedPause::Open(Engine::Scene& scene)
	{
		if (!open && document)
		{
			SetOpen(scene, true);
		}
	}

	void ThemedPause::Show(Engine::Scene& scene, int pageIndex, int rowIndex)
	{
		Open(scene);
		Select(pageIndex, rowIndex, false);
	}

	void ThemedPause::Close(Engine::Scene& scene)
	{
		if (!open)
		{
			return;
		}

		const bool resume = pausedHere;
		SetOpen(scene, false);

		if (resume)
		{
			scene.DispatchCommand("resume");
		}
	}

	void ThemedPause::Leave(Engine::Scene& scene, const std::string& command)
	{
		SetOpen(scene, false);
		scene.DispatchCommand("play");

		if (OnLeave)
		{
			OnLeave(command);
			return;
		}

		scene.DispatchCommand(command);
	}

	bool ThemedPause::Update(Engine::Scene& scene, bool escapeOpens)
	{
		const bool escapePressed = escape.Pressed(scene);

		if (!open)
		{
			// Development captures: open on a page after so many frames.
			static const std::pair<int, int> test = []
			{
				const char* text = std::getenv("SWIM_PAUSE_TEST");

				if (!text)
				{
					return std::pair{ 0, 0 };
				}

				char* rest = nullptr;
				const int frames = static_cast<int>(std::strtol(text, &rest, 10));
				const int pageIndex = rest ? static_cast<int>(std::strtol(rest, nullptr, 10)) : 0;
				return std::pair{ frames, pageIndex };
			}();

			if (test.first > 0 && ++testFrames == test.first)
			{
				Open(scene);
				Select(test.second, 1, false);
				return open;
			}

			if (escapePressed && escapeOpens)
			{
				Open(scene);
			}

			return open;
		}

		if (pausedHere)
		{
			const auto state = scene.GetExecutionState();
			seenPaused = seenPaused || state == Engine::EngineState::Paused;

			if (seenPaused && state == Engine::EngineState::Playing)
			{
				SetOpen(scene, false); // Resumed some other way (the console, a hotkey).
				return true;
			}
		}

		const auto* input = scene.GetInputSystem();

		if (!input)
		{
			return true;
		}

		const float ly = input->GetAnyGamepadAxis(GamepadAxis::LeftY);
		const float lx = input->GetAnyGamepadAxis(GamepadAxis::LeftX);
		const std::array<bool, 12> pad = {
			input->IsAnyGamepadButtonDown(GamepadButton::DpadUp),
			input->IsAnyGamepadButtonDown(GamepadButton::DpadDown),
			input->IsAnyGamepadButtonDown(GamepadButton::DpadLeft),
			input->IsAnyGamepadButtonDown(GamepadButton::DpadRight),
			input->IsAnyGamepadButtonDown(GamepadButton::South),
			input->IsAnyGamepadButtonDown(GamepadButton::East),
			input->IsAnyGamepadButtonDown(GamepadButton::Start),
			input->IsAnyGamepadButtonDown(GamepadButton::LeftShoulder),
			input->IsAnyGamepadButtonDown(GamepadButton::RightShoulder),
			ly < -0.5f,
			ly > 0.5f,
			std::abs(lx) > 0.5f,
		};
		const auto fresh = [&](std::size_t i) { return pad[i] && !padWas[i]; };
		bool anyPad = false;

		for (std::size_t i = 0; i < pad.size(); ++i)
		{
			anyPad = anyPad || fresh(i);
		}

		const auto key = [&](KeyCode code) { return input->IsKeyTriggered(code); };
		const bool anyKey = key(KeyCode::W) || key(KeyCode::S) || key(KeyCode::A) || key(KeyCode::D) || key(KeyCode::Up) || key(KeyCode::Down) ||
			key(KeyCode::Left) || key(KeyCode::Right) || key(KeyCode::Enter) || key(KeyCode::Q) || key(KeyCode::E);

		if (anyPad != anyKey)
		{
			gamepad = anyPad;
		}

		// Held directions repeat after a moment.
		const int vertical = (input->IsKeyDown(KeyCode::Down) || input->IsKeyDown(KeyCode::S) || pad[1] || pad[10] ? 1 : 0) -
			(input->IsKeyDown(KeyCode::Up) || input->IsKeyDown(KeyCode::W) || pad[0] || pad[9] ? 1 : 0);
		const int horizontal = (input->IsKeyDown(KeyCode::Right) || input->IsKeyDown(KeyCode::D) || pad[3] || lx > 0.5f ? 1 : 0) -
			(input->IsKeyDown(KeyCode::Left) || input->IsKeyDown(KeyCode::A) || pad[2] || lx < -0.5f ? 1 : 0);
		const int direction = vertical != 0 ? vertical * 2 : horizontal;
		int step = 0;
		const double now = Now();

		if (direction == 0)
		{
			held = 0;
		}
		else if (direction != held)
		{
			held = direction;
			repeat = now + 0.38;
			step = direction;
		}
		else if (now >= repeat)
		{
			repeat = now + 0.075;
			step = direction;
		}

		const bool pressed = key(KeyCode::Enter) || key(KeyCode::Space) || fresh(4);
		const bool back = escapePressed || key(KeyCode::Backspace) || fresh(5) || fresh(6) ||
			(document && document->GetFocus() && key(KeyCode::Escape));
		const int section = (key(KeyCode::E) || fresh(8) ? 1 : 0) - (key(KeyCode::Q) || fresh(7) ? 1 : 0);
		padWas = pad;

		const auto [mouseX, mouseY] = input->GetMousePosition();
		const bool pointed = mouseX != mouseWas.X || mouseY != mouseWas.Y;
		mouseWas = { mouseX, mouseY };

		if (const int over = std::exchange(hoverRow, -1); over >= 0 && (pointed || pages[page].RowHeight <= 0.0f))
		{
			Select(page, over, true);
		}

		if (const float wheel = input->GetMouseScrollDelta(); wheel != 0.0f && pages[page].RowHeight > 0.0f)
		{
			Scroll(page, nodes[page].Scroll - wheel * 2.0f * pages[page].RowHeight);
		}

		if (back)
		{
			Close(scene);
			return true;
		}

		if (clickPage >= 0)
		{
			const int clickedPage = std::exchange(clickPage, -1);
			const int clickedRow = std::exchange(clickRow, -1);
			const int change = std::exchange(clickChange, 0);

			if (clickedRow < 0)
			{
				Select(clickedPage, 0, true);
			}
			else
			{
				Select(clickedPage, clickedRow, true);

				if (change != 0)
				{
					Change(change);
				}
				else
				{
					Activate();
				}
			}

			return true;
		}

		if (section != 0)
		{
			Select(page + section, 0, true);
		}
		else if (step == 2 || step == -2)
		{
			const int count = static_cast<int>(pages[page].Rows.size());

			if (count > 0)
			{
				Select(page, Next(page, row, step / 2), true);
			}
		}
		else if (step != 0)
		{
			Change(step);
		}

		if (pressed && open)
		{
			Activate();
		}

		if (open)
		{
			Refresh();
		}

		return true;
	}

} // namespace Engine
