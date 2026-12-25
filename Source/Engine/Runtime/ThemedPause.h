#pragma once

#include "Engine/Runtime/PauseMenu.h"
#include "Engine/Systems/UI/UiDocument.h"
#include "Engine/Runtime/GameGraphics.h"

#include <entt/entt.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Swim::Text
{
	class FontCollection;
} // namespace Swim::Text

namespace Engine
{
	class Scene;
} // namespace Engine

// A game's own pause screen, in its own colours and type: a title, pages of rows in categories
// along the top (the game, its controls, audio, ...) and a side panel describing the row picked.
// Keyboard, mouse and any gamepad: up and down pick a row, left and right change a value (or
// the page on a row without one), Q E / LB RB always change the page, Enter / A presses,
// Escape / B / Start resumes. Rows are buttons, sliders, toggles or plain information.
namespace Engine
{

	struct PauseTheme
	{
		using Fonts = std::shared_ptr<const Swim::Text::FontCollection>;

		Fonts Display; // The title.
		Fonts Label;   // Tabs and rows.
		Fonts Small;   // Values, details, the key legend.
		Swim::UI::UiTextOptions Text; // Shadows, italics.
		std::uint32_t Backdrop = 0x000000;
		float BackdropAlpha = 0.55f;
		std::uint32_t Panel = 0x07090c; // The wash behind the rows and the side panel.
		std::uint32_t Accent = 0x3fd4ff;
		std::uint32_t Accent2 = 0x3fd4ff; // Gradients and the active tab's bar end.
		std::uint32_t Highlight = 0xffffff;
		std::uint32_t Body = 0xc8d0d6;
		std::uint32_t Muted = 0x6b7680;
		std::string Kicker = "PAUSED";
		std::string Title;
		std::string Subtitle;
		float TitleSize = 92.0f;
		float RowSize = 26.0f;
		float RowsTop = 330.0f; // Where the tabs end and the rows start (reference 1080 high).
		bool Spaced = false; // Tracked capitals in the tabs and kicker.
		float Lean = 0.0f;	 // Rows step right as they go down (a slanted screen).
		bool PauseSimulation = true; // False for a settings screen over a live menu.
		bool ShowBackdrop = true;
		bool SidePanel = true; // False: the description sits under the rows (a hero on the right).
	};

	struct PauseRow
	{
		enum class Kind : std::uint8_t
		{
			Button,
			Slider,
			Toggle,
			Info,
			Header, // Over the rows of a section: never picked.
		};

		Kind Type = Kind::Button;
		std::string Label;
		std::string Detail; // The side panel's text (Info rows: the right-hand column).
		std::function<void()> Press;
		std::function<float()> Get; // Slider 0..1, toggle 0 or 1.
		std::function<void(float)> Set;
		float Step = 0.05f;
		std::function<std::string(float)> Format; // A slider's value as text (default: percent).
		bool Choice = false; // A slider of a few named values: the name between the arrows, no bar.
		std::function<std::string()> Text;		  // A live right-hand column (Info and Button rows).
	};

	struct PausePage
	{
		std::string Name;
		std::vector<PauseRow> Rows;
		// 0: the rows close up until all of them fit. Otherwise they are this high, and a page with more
		// of them than fit scrolls (the picked row stays in view; the mouse wheel).
		float RowHeight = 0.0f;
	};

	// The kept volumes: master, music, effects, ambience and interface (see Volumes.h).
	PausePage MakeAudioPage(Engine::Scene& scene, std::string name = "AUDIO");

	// The graphics profile, the options one by one and the picture style (see GameGraphics.h).
	PausePage MakeGraphicsPage(GameGraphics::Game& game, std::string name = "GRAPHICS");

	class ThemedPause
	{

	  public:

		void Build(Engine::Scene& scene, PauseTheme theme, std::vector<PausePage> pages);

		// Once per frame. True while it is up (and for the frame it closes): the scene ignores its
		// own input then. Escape opens it unless `escapeOpens` is false.
		bool Update(Engine::Scene& scene, bool escapeOpens = true);

		void Open(Engine::Scene& scene);

		void Close(Engine::Scene& scene);

		// Let go of the pause and run a command (load another scene).
		void Leave(Engine::Scene& scene, const std::string& command);

		void Reset();

		bool IsOpen() const { return open; }

		// Opens it (if it is not) on a page and row.
		void Show(Engine::Scene& scene, int pageIndex, int rowIndex);

		int GetPage() const { return page; }

		int GetRow() const { return row; }

		// Every move, change and press, for the game's own sounds (true: a press).
		std::function<void(bool press)> OnSound;
		std::function<void(const std::string& command)> OnLeave; // Instead of running it at once.

		// The row picked changed (page, row).
		std::function<void(int page, int row)> OnHighlight;

	  private:

		struct RowNodes
		{
			Swim::UI::UiNodeId Box, Mark, Label, Value, Track, Fill, Less, More;
			float TextSize = 26.0f;
		};

		struct PageNodes
		{
			Swim::UI::UiNodeId Column, Tab, TabLabel, TabBar;
			std::vector<RowNodes> Rows;
			float Scroll = 0.0f;
		};

		RowNodes MakeRow(Swim::UI::UiNodeId column, int pageIndex, int rowIndex);
		void SetOpen(Engine::Scene& scene, bool value);
		void Select(int pageIndex, int rowIndex, bool sound);
		void Change(int direction);
		void Activate();
		void Refresh();
		int Next(int pageIndex, int from, int direction) const; // The next row there that can be picked.
		float Room() const; // For the rows, from the tabs down.
		void Scroll(int pageIndex, float to);
		void SetLabel(Swim::UI::UiNodeId node, const PauseTheme::Fonts& fonts, const std::string& text, float size);
		void SetColour(Swim::UI::UiNodeId node, std::uint32_t colour, float alpha = 1.0f);
		Swim::UI::UiNodeId MakeLabel(Swim::UI::UiNodeId parent, const PauseTheme::Fonts& fonts, const std::string& text, float size, std::uint32_t colour,
			const Swim::UI::UiStyle* style = nullptr);

		Engine::EscapeKey escape;
		PauseTheme theme;
		std::vector<PausePage> pages;
		std::vector<PageNodes> nodes;
		std::shared_ptr<Swim::UI::UiDocument> document;
		entt::entity canvas = entt::null;
		Swim::UI::UiNodeId detailTitle, detailText, legend;
		Engine::Scene* owner = nullptr;
		int page = 0;
		int row = 0;
		// Pointer events only note what was asked: the document is busy while they run.
		int clickPage = -1;
		int clickRow = -1;
		int clickChange = 0;
		int hoverRow = -1;
		Swim::UI::UiPoint mouseWas; // Rows that scroll under a still pointer are not pointed at.
		bool open = false;
		bool pausedHere = false;
		bool seenPaused = false;
		bool gamepad = false;
		std::array<bool, 12> padWas{};
		double repeat = 0.0;
		int held = 0;
		int testFrames = 0; // Development: SWIM_PAUSE_TEST="<frames> <page>" opens it by itself.

	};

} // namespace Engine
