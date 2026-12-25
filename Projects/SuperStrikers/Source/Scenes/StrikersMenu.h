#pragma once

#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Scene/Scene.h"
#include "StrikersGraphics.h"
#include "Sim/MatchDay.h"
#include "StrikersAudio.h"
#include "StrikersInput.h"
#include "Ui/StrikersBindList.h"
#include "Ui/StrikersGlyphs.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersRows.h"
#include "Ui/StrikersShowcase.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace SuperStrikers
{

	// Super Strikers' front end: what to play, whose side, against whom, by which rules, in what
	// weather and with every slider; the cup's page with its table, tree and the matches being
	// played; training; settings and how to play. Works the same with a gamepad, the keys and the
	// mouse. Starts StrikersMatch with SuperStrikers::CurrentSession().
	class StrikersMenu : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		enum class Page
		{
			Main,
			Side,	  // Whose captain.
			Opponent,
			Setup,	  // Tabs: the match, rules, weather, sliders.
			CupSetup,
			Board,	  // The cup being played.
			Arena,
			Settings, // Tabs: game, graphics, audio, music, controls.
			Help,	  // Tabs: basics, tricks, power-ups, captains.
		};

		// What a captain is being picked for.
		enum class Purpose
		{
			Match,
			Watch,
			Cup,
			Arena,
		};

		using Row = SuperStrikers::RowList::Row;

		void Go(Page next, int nextTab = 0);
		void Back();
		void Build();
		void Turn(int by); // Tabs.
		void Start();	   // The match that has been set up.
		void PlayFixture(int fixture);
		void Leave(const std::string& command);
		void Sound(const char* name);

		void BuildMain();
		void BuildSide();
		void BuildSetup();
		void BuildCupSetup();
		void BuildBoard();
		void BuildArena();
		void BuildSettings();
		void BuildHelp();

		// Parts of pages.
		void Open(const char* name);
		void Heading(const std::string& title, const std::vector<std::string>& tabs = {});
		void List(std::vector<Row> rows, int selected = 0);
		void Legend(std::vector<SuperStrikers::PromptRow::Item> items);
		void SetupLegend();

		// The captains' page.
		void PickTeam(int team, int before);
		int ShownAs(int team); // On the page of captains: the one picked already has an evil twin.
		int& Picked();
		void Confirm();

		// The cup's page.
		void UpdateBoard(float realDt);
		void FillStandings();
		void ThrowConfetti();

		void BeginFolder();
		void EndFolder(bool keep);

		void ShowDetail(bool slide = true);

		Engine::GameGraphics::Look look{ SuperStrikers::GraphicsSettings() };
		SuperStrikers::StrikersInput input;
		SuperStrikers::StrikersMusic music;
		SuperStrikers::Showcase showcase;
		std::unique_ptr<Engine::UiPage> ui; // The page: thrown away for the next.
		std::string shown;					// Its prefab.
		bool fresh = false;					// It has just been opened.
		bool keepPlace = false;				// Its list stays where it is.
		bool artThere = false;				// When it was filled.
		SuperStrikers::Kit::Sheet keys;		// Those of the help pages: drawn as they are bound.
		std::vector<SuperStrikers::Kit::Node> drawnKeys;
		SuperStrikers::Kit::Sheet confetti;
		SuperStrikers::RowList list;
		bool hasList = false;
		SuperStrikers::BindList binds; // The settings' last tab.
		bool hasBinds = false;
		SuperStrikers::PromptRow legend;
		std::vector<SuperStrikers::PromptRow::Item> prompts;
		std::string detailShown;
		Page page = Page::Main;
		Purpose purpose = Purpose::Match;
		int tab = 0;
		std::vector<std::string> tabs;
		std::vector<int> rowOf; // Where the list stood on each page.
		bool rebuild = false;	// Asked for by a row, done once it has returned.
		bool keepRow = false;
		bool still = false; // The same page with something on it changed: nothing but that moves.
		bool nudge = false; // The value that was changed moves a little.
		int promptStamp = 0; // PromptStamp the page was drawn for.
		int released = 0;	 // Frames since a mouse button was down.

		// Pointer events only note what was asked.
		int clickedTab = -1;
		int clickedTeam = -1;
		int clickedPrompt = -1;

		SuperStrikers::SliderGroup sliderGroup = SuperStrikers::SliderGroup::Count; // The section open; Count: the list of them.
		int sectionRow = 0;
		void OpenSection(SuperStrikers::SliderGroup group);
		int sliderSide = -1; // Whose sliders: 0 home, 1 away, -1 both.
		SuperStrikers::CupFormat cupFormat = SuperStrikers::CupFormat::Knockout8;

		std::unique_ptr<SuperStrikers::MatchDay> day; // The rest of the cup's round.
		std::vector<int> fixtures;	   // Rows of the board.
		float boardWait = 0.0f;
		bool narrow = false; // The cup's page has no room for whole names.

		std::unique_ptr<Engine::UiPage> folder; // Where the music folder is typed in.
		bool editing = false;

		float time = 0.0f;
		int shownFor = 0;
		bool leaving = false;

	};

} // namespace SuperStrikers
