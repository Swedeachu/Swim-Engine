#pragma once

#include "Sim/Match.h"
#include "Engine/Runtime/PauseMenu.h"
#include "Engine/Runtime/UiPage.h"
#include "StrikersInput.h"
#include "Ui/StrikersBindList.h"
#include "Ui/StrikersGlyphs.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersRows.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The pause screen of a match: resume, every slider, the rules, the weather, the bench, the music,
// graphics, audio and the controls, all of it live while the match stands still behind.
namespace SuperStrikers
{

	class StrikersPause
	{

	  public:

		// Each may be empty. The values themselves are kept in CurrentSession (and saved when the
		// screen closes); these say that something changed. Style and control are the match's own.
		struct Hooks
		{
			std::function<void()> Restart;
			std::function<void()> Replay; // The last few seconds again. The screen closes first.
			std::function<void()> Quit;	  // To the menu (or the cup's page).
			std::function<void(const Tuning&)> Tuned;
			std::function<void(const MatchRules&)> Ruled;
			std::function<void(const Weather&)> Weathered;
			std::function<Style(int team)> GetStyle;
			std::function<void(int team, const Style&)> SetStyle;
			std::function<void(bool manager)> Managed; // The person coaches (true) or plays.
		};

		// playerSide: 0, 1, or -1 when nobody plays (watching).
		void Build(Engine::Scene& scene, int home, int away, int playerSide, Hooks hooks);

		// Once a frame. True while it is up, and for the frame it closes.
		bool Update(Engine::Scene& scene, bool escapeOpens = true);

		void Open(Engine::Scene& scene);

		void Close(Engine::Scene& scene);

		void Show(Engine::Scene& scene, int page, int row);

		bool IsOpen() const { return screen != nullptr && !closing; }

		// The keys are being changed, over the screen.
		bool Choosing() const { return keys != nullptr; }

		void Reset();

	  private:

		struct Page
		{
			std::string Name;
			bool Long = false; // In the list with the smaller rows.
			std::vector<RowList::Row> Rows;
		};

		void Turn(int to, int row); // To a page.
		void Handle(Engine::Scene& scene, bool escaped, float realDt);
		void Tell();
		void OpenKeys(Engine::Scene& scene);
		void UpdateKeys(Engine::Scene& scene);
		void CloseKeys();

		Engine::EscapeKey escape;
		std::unique_ptr<Engine::UiPage> screen; // While it is up.
		RowList list;
		std::vector<Page> pages;
		int page = 0;
		int clickedTab = -1;
		std::uint32_t accent = 0; // The side's colour.
		std::string title;
		bool closing = false;
		bool pausedHere = false;
		bool seenPaused = false;
		Hooks hooks;
		SliderGroup group = SliderGroup::Count; // The section of sliders open; Count: the list of them.
		std::optional<SliderGroup> groupAsked;
		std::function<std::vector<RowList::Row>()> makeSliders;
		int slidersPage = -1;
		void OpenSection(SliderGroup next);
		int side = -1; // Whose sliders are turned: 0, 1 or -1 both.

		// The page with the keys, over the screen.
		std::unique_ptr<Engine::UiPage> keys;
		BindList binds;
		PromptRow legend;
		StrikersInput input;
		int asked = -1; // A prompt that was clicked.
		bool keysAsked = false;
		int settle = 0; // Frames until the pause screen listens again.

	};

} // namespace SuperStrikers
