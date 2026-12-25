#include "Scenes/StrikersMenu.h"

#include "Engine/Runtime/Volumes.h"
#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/ConsoleVariable.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "StrikersCommands.h"
#include "StrikersSession.h"
#include "Ui/StrikersBoards.h"
#include "Ui/StrikersLook.h"
#include "Ui/StrikersOptions.h"
#include "StrikersGraphics.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <utility>

namespace SuperStrikers
{

	using Options::Choice;
	using Options::Header;
	using Options::PressRow;
	using Swim::UI::UiEvent;
	using Swim::UI::UiEventKind;

	namespace
	{

		constexpr float LegendSize = 32.0f;

		constexpr const char* FormatNames[] = { "FOUR SIDES", "EIGHT SIDES", "GROUPS, THEN KNOCKOUT", "LEAGUE" };
		constexpr const char* FormatTexts[] = {
			"Two semi-finals and a final. Over in one sitting.",
			"Quarter-finals, semi-finals, final. Lose once and you are out.",
			"All twelve. Four groups of three, the best two of each go on to the quarter-finals.",
			"All twelve, everybody against everybody once. Three points for a win.",
		};
		constexpr const char* DrillNames[] = { "SHOOTING", "DEFENDERS", "CROSSES", "PENALTIES" };
		constexpr const char* DrillTexts[] = {
			"You, the ball and a keeper who has nothing better to do.",
			"The same, with people in the way.",
			"A teammate feeds the ball in from the side. Meet it.",
			"From the spot, one after another.",
		};

		std::string Folder()
		{
			const std::u8string path = Engine::SharedMusic().Folder().generic_u8string();
			return { reinterpret_cast<const char*>(path.data()), path.size() };
		}

		std::uint32_t NewSeed()
		{
			return static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count() & 0x7fffffff) | 1u;
		}

		// The row the settings were left at because the device had to be made anew; else -1.
		int cameBackTo = -1;

	} // namespace

	int StrikersMenu::Init()
	{
		Engine::ApplyVolume(*this);

		if (look.Enter(*this))
		{
			Showcase::Light(*this);
		}

		const Engine::GameGraphics::FrameScope graphics(*this, true);
		time = boardWait = 0.0f;
		shownFor = 0;
		leaving = editing = rebuild = false;
		page = Page::Main;
		tab = 0;
		rowOf.assign(16, 0);
		CurrentSession().Autopilot = false; // A switch for test runs, not something to pick.
		showcase.Build(*this);
		music.Enter(*this, Place::Menu);
		input = {};
		binds = {};
		hasBinds = still = nudge = false;

		if (auto* render = GetRenderServices(); render && render->Ui)
		{
			folder = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/MusicFolder.swimprefab");
			folder->SetVisible(false);
			folder->SetInteractive(false);
		}

		Engine::ScreenSwipe::Prepare(*this);
		cupFormat = CurrentSession().Cup.Running() ? CurrentSession().Cup.Format() : cupFormat;

		// Where a command, or the end of a match, wants us.
		struct Where
		{
			const char* Name;
			Page Which;
			int Tab;
		};

		constexpr Where places[] = { { "side", Page::Side, 0 }, { "opponent", Page::Opponent, 0 }, { "setup", Page::Setup, 0 }, { "rules", Page::Setup, 1 }, { "weather", Page::Setup, 2 },
			{ "sliders", Page::Setup, 3 }, { "cup", Page::CupSetup, 0 }, { "board", Page::Board, 0 }, { "arena", Page::Arena, 0 }, { "game", Page::Settings, 0 }, { "graphics", Page::Settings, 1 },
			{ "audio", Page::Settings, 2 }, { "music", Page::Settings, 3 }, { "controls", Page::Settings, 4 }, { "basics", Page::Help, 0 }, { "tricks", Page::Help, 1 }, { "powers", Page::Help, 2 },
			{ "captains", Page::Help, 3 } };
		const std::string wanted = TakeMenuPage();

		for (const Where& where : places)
		{
			if (wanted == where.Name)
			{
				page = where.Which;
				tab = where.Tab;
			}
		}

		if (wanted == "watch") // The setup of one to look at.
		{
			page = Page::Setup;
			purpose = Purpose::Watch;
		}
		else if (page == Page::Setup || page == Page::Side || page == Page::Opponent)
		{
			purpose = Purpose::Match;
		}

		if (const int row = std::exchange(cameBackTo, -1); row >= 0 && page == Page::Settings)
		{
			// A graphics profile rebuilt the device: for the person this is still the same page.
			rowOf[static_cast<std::size_t>(page)] = row;
			keepRow = still = nudge = true;
		}

		Build();
		return 0;
	}

	void StrikersMenu::Sound(const char* name) { Kit::PlayUi(*this, name); }

	// --- From page to page. -----------------------------------------------------------------

	void StrikersMenu::Go(Page next, int nextTab)
	{
		if (hasList)
		{
			rowOf[static_cast<std::size_t>(page)] = list.Selected();
		}

		if (page == Page::Settings || page == Page::Setup || page == Page::CupSetup || page == Page::Arena)
		{
			SaveSession();
		}

		page = next;
		tab = nextTab;
		keepRow = true;
		rebuild = true;
		still = nudge = false;
	}

	void StrikersMenu::Back()
	{
		if (page == Page::Main)
		{
			return;
		}

		Sound("back");

		if (page == Page::Setup && tab == 3 && sliderGroup != SliderGroup::Count)
		{
			OpenSection(SliderGroup::Count);
			return;
		}

		switch (page)
		{
		case Page::Opponent:
			Go(Page::Side);
			break;
		case Page::Setup:
			Go(Page::Opponent);
			break;
		case Page::Side:
			Go(purpose == Purpose::Cup ? Page::CupSetup : purpose == Purpose::Arena ? Page::Arena : Page::Main);
			break;
		default:
			Go(Page::Main);
			break;
		}
	}

	void StrikersMenu::Turn(int by)
	{
		if (tabs.empty() || by == 0)
		{
			return;
		}

		const int count = static_cast<int>(tabs.size());
		tab = ((tab + by) % count + count) % count;
		sliderGroup = SliderGroup::Count;
		sectionRow = 0;
		keepRow = false;
		rebuild = true;
		still = nudge = false;
		SaveSession();
		Sound("select");
	}

	void StrikersMenu::Leave(const std::string& command)
	{
		if (leaving)
		{
			return;
		}

		leaving = true;
		SaveSession();
		Sound("swipe");
		Engine::ScreenSwipe::Go(*this, command);
	}

	void StrikersMenu::Start()
	{
		Session& session = CurrentSession();
		session.Mode = purpose == Purpose::Watch ? PlayMode::Watch : purpose == Purpose::Arena ? PlayMode::Arena : PlayMode::Exhibition;
		session.CupFixture = -1;
		session.Seed = NewSeed();
		Sound("go");
		Leave("load StrikersMatch Super Strikers");
	}

	void StrikersMenu::PlayFixture(int fixture)
	{
		Session& session = CurrentSession();
		session.Mode = PlayMode::Cup;
		session.CupFixture = fixture;
		day.reset();
		Sound("go");
		Leave("load StrikersMatch Super Strikers");
	}

	// The prefab of a page. The same one again only gets other things said.
	void StrikersMenu::Open(const char* name)
	{
		if (!still || name != shown)
		{
			legend = {};
			binds = {};
			list = {};
			confetti = {};
			detailShown.clear();
			ui = std::make_unique<Engine::UiPage>(*this, std::string("Assets/Ui/") + name + ".swimprefab");
			shown = name;
			fresh = true;
			legend.OnClick = [this](Button what) { clickedPrompt = static_cast<int>(what); };
			legend.Build(*this, *ui, "Foot/Prompts", LegendSize);
		}

		still = false;
	}

	void StrikersMenu::Build()
	{
		if (!folder) // Nothing to show it with.
		{
			return;
		}

		rebuild = fresh = false;
		const bool stay = std::exchange(keepRow, false);
		const bool same = still;
		const bool moves = std::exchange(nudge, false);
		keepPlace = stay && same;
		hasList = hasBinds = false;
		promptStamp = PromptStamp();
		artThere = Art::Ready();
		tabs.clear();
		clickedTab = clickedTeam = clickedPrompt = -1;

		if (page != Page::Board)
		{
			day.reset(); // Played again when we come back: the same, from the same seeds.
		}

		switch (page)
		{
		case Page::Main:
			BuildMain();
			break;
		case Page::Side:
		case Page::Opponent:
			BuildSide();
			break;
		case Page::Setup:
			BuildSetup();
			break;
		case Page::CupSetup:
			BuildCupSetup();
			break;
		case Page::Board:
			BuildBoard();
			break;
		case Page::Arena:
			BuildArena();
			break;
		case Page::Settings:
			BuildSettings();
			break;
		case Page::Help:
			BuildHelp();
			break;
		}

		if (stay && fresh && hasList && rowOf[static_cast<std::size_t>(page)] > 0)
		{
			list.Select(rowOf[static_cast<std::size_t>(page)]);
		}

		if (moves && hasList)
		{
			list.Nudge(0);
		}

		ShowDetail(!same);
		legend.Set(prompts, input.UsingGamepad());
	}

	void StrikersMenu::Heading(const std::string& title, const std::vector<std::string>& names)
	{
		Engine::UiView& view = ui->GetView();
		view.SetText("Heading/Text", title);
		tabs = names;
		view.Repeat("Tabs/Tab", names.size());

		for (int i = 0; i < static_cast<int>(names.size()); ++i)
		{
			const bool here = i == tab;
			Engine::UiView& one = view.GetRow("Tabs/Tab", static_cast<std::size_t>(i));
			Paint(one, "", Art::Piece::Slant, here ? Kit::Paper : Kit::Tar, here ? 1.0f : 0.9f);
			one.SetText("Text", names[static_cast<std::size_t>(i)]);
			one.SetTextColor("Text", Rgb(here ? Kit::Ink : Kit::Chalk));

			if (fresh)
			{
				Listen(*ui, one.Find(""), UiEventKind::Click, [this, i](const UiEvent&) { clickedTab = i; });
			}
		}
	}

	void StrikersMenu::List(std::vector<Row> rows, int selected)
	{
		if (fresh)
		{
			list.Build(*ui);
		}

		list.Set(std::move(rows), selected, keepPlace && !fresh);
		hasList = true;
	}

	// What the picked row means, beside the list or under it.
	void StrikersMenu::ShowDetail(bool slide)
	{
		const Row* row = hasList ? list.Current() : nullptr;

		if (!row)
		{
			return;
		}

		const std::string key = row->Label + '|' + row->Detail;

		if (key != detailShown)
		{
			detailShown = key;
			(*ui)->SetText("Detail/Title", Kit::Upper(row->Label));
			(*ui)->SetText("Detail/Text", row->Detail);

			if (slide)
			{
				(*ui)->Play("Another");
			}
		}
	}

	void StrikersMenu::Legend(std::vector<PromptRow::Item> items) { prompts = std::move(items); }

	// --- The first page. --------------------------------------------------------------------

	void StrikersMenu::BuildMain()
	{
		Session& session = CurrentSession();
		showcase.Show(*this, session.PlayerAway ? session.Away : session.Home);

		Open("MenuTitle");
		std::vector<Row> rows;
		rows.push_back(PressRow("PLAY MATCH", "", [this] { purpose = Purpose::Match, Go(Page::Side); }, true));
		rows.push_back(PressRow("CUP", "", [this] { Go(CurrentSession().Cup.Running() ? Page::Board : Page::CupSetup); }));

		if (session.Cup.Running())
		{
			rows.back().Value = [&session] { return session.Cup.Finished() ? std::string("FINISHED") : session.Cup.RoundName(session.Cup.Round()); };
		}

		rows.push_back(PressRow("ARENA", "", [this] { Go(Page::Arena); }));
		rows.push_back(PressRow("WATCH", "", [this] { purpose = Purpose::Watch, Go(Page::Side); }));
		rows.push_back(PressRow("SETTINGS", "", [this] { Go(Page::Settings); }));
		rows.push_back(PressRow("HOW TO PLAY", "", [this] { Go(Page::Help); }));
		rows.push_back(PressRow("QUIT", "", [this] { Leave("quit"); }));
		List(std::move(rows));
		(*ui)->SetVisible("Career", GetCareer().Matches > 0);

		if (const Career& career = GetCareer(); career.Matches > 0)
		{
			std::string line = std::to_string(career.Matches) + (career.Matches == 1 ? " MATCH   " : " MATCHES   ") + std::to_string(career.Wins) + " WON   " + std::to_string(career.Goals) + " GOALS";
			line += career.Cups > 0 ? "   " + std::to_string(career.Cups) + (career.Cups == 1 ? " CUP" : " CUPS") : "";
			(*ui)->SetText("Career", line);
		}

		Legend({ { Button::Confirm, "SELECT" } });
	}

	// --- The captains. ----------------------------------------------------------------------

	int& StrikersMenu::Picked()
	{
		// Playing away, one's own side is the second.
		Session& session = CurrentSession();
		const bool away = session.PlayerAway && purpose == Purpose::Match;
		return (page == Page::Opponent) != away ? session.Away : session.Home;
	}

	int StrikersMenu::ShownAs(int team)
	{
		// As the one who meets them would see them.
		const Session& session = CurrentSession();
		return page == Page::Opponent && &Picked() == &session.Away ? SidesOf(session.Home, team)[1] : team;
	}

	void StrikersMenu::BuildSide()
	{
		Session& session = CurrentSession();
		const bool second = page == Page::Opponent;

		Open("MenuCaptain");
		Heading(purpose == Purpose::Watch ? (second ? "AGAINST WHOM" : "WHO PLAYS") : second ? "YOUR OPPONENT" : "YOUR CAPTAIN");
		Engine::UiView& view = ui->GetView();
		view.Repeat("Sides/Side", TeamCount);

		for (int i = 0; i < TeamCount; ++i)
		{
			Engine::UiView& side = view.GetRow("Sides/Side", static_cast<std::size_t>(i));
			PaintCrest(side, "Crest", ShownAs(i));
			PaintCrest(side, "Picked crest", ShownAs(i));

			if (fresh)
			{
				Listen(*ui, side.Find(""), UiEventKind::Click, [this, i](const UiEvent&) { clickedTeam = i; });
			}
		}

		PickTeam(Picked(), Picked());
		Legend({ { Button::Confirm, second || purpose == Purpose::Cup || purpose == Purpose::Arena ? "CHOOSE" : "NEXT" }, { Button::Extra, "ANY" }, { Button::Back, "BACK" } });
	}

	void StrikersMenu::PickTeam(int team, int before)
	{
		Picked() = team;
		const int shown = ShownAs(team);
		showcase.Show(*this, shown);
		Engine::UiView& view = ui->GetView();
		const float step = view.GetDocument().GetStyle(view.GetRow("Sides/Side", 0).Find("")).Width.Value;
		view.SetOffset("Sides/Mark", { step * static_cast<float>(team), 0.0f });

		if (team != before)
		{
			// It runs along from where it was.
			Swim::UI::UiTweenDesc slide;
			slide.Seconds = 0.12f;
			ui->GetDocument()->Tween(view.Find("Sides/Mark"), { .Translate = Swim::UI::UiPoint{ 0, 0 } }, slide, { .Translate = Swim::UI::UiPoint{ step * static_cast<float>(before - team), 0 } });
		}

		for (int i = 0; i < TeamCount; ++i)
		{
			Engine::UiView& side = view.GetRow("Sides/Side", static_cast<std::size_t>(i));
			side.SetVisible("Crest", i != team);
			side.SetVisible("Picked crest", i == team);
		}

		if (team != before)
		{
			view.GetRow("Sides/Side", static_cast<std::size_t>(team)).Play("Picked");
		}

		// Who it is.
		const TeamInfo& info = GetTeam(shown);
		const std::uint32_t colour = Kit::TeamColour(shown);
		view.SetVisible("Stand-in", !Cast::Ready(shown, 1)); // A big crest until the captain can be shown.
		Paint(view, "Stand-in/Splat", Art::Piece::Splat, Kit::Mix(colour, Kit::Ink, 0.45f), 0.9f);
		PaintCrest(view, "Stand-in/Crest", shown);
		Paint(view, "Captain", Art::Piece::Strip, colour);
		view.SetText("Captain/Text", Kit::Upper(info.Captain));
		view.SetTextColor("Captain/Text", Rgb(Kit::OnColour(colour)));
		view.SetText("Club/Text", Kit::Upper(info.Name));
		view.SetText("Epithet", info.Epithet);
		view.SetText("Motto", std::string("\"") + info.Motto + "\"");
		Boards::FillRatings(view, shown);

		// What only this side has.
		Paint(view, "Move/Icon", Art::AbilityIcon(info.Ability), Kit::Hex(info.Accent));
		view.SetText("Move/Name", Kit::Upper(info.AbilityName));
		view.SetText("Own/Text", info.AbilityText);
		view.SetText("Crew/Text", Kit::Upper(info.Minion));
		view.SetText("Ground/Text", Kit::Upper(GetStadium(static_cast<int>(info.Home)).Name));
		view.Play("Side");
	}

	void StrikersMenu::Confirm()
	{
		Sound("select");

		if (page == Page::Opponent)
		{
			Go(Page::Setup);
		}
		else
		{
			Go(purpose == Purpose::Cup ? Page::CupSetup : purpose == Purpose::Arena ? Page::Arena : Page::Opponent);
		}
	}

	// --- The match to be. -------------------------------------------------------------------

	void StrikersMenu::BuildSetup()
	{
		Session& session = CurrentSession();
		const bool watch = purpose == Purpose::Watch;
		const auto sides = SidesOf(session.Home, session.Away);
		showcase.Show(*this, sides[0], sides[1]);
		Open("MenuList");
		Heading(watch ? "THE BROADCAST" : "THE MATCH", { "MATCH", "RULES", "WEATHER", "SLIDERS" });
		const auto touched = [&session] { session.PresetIndex = -1; };
		std::vector<Row> rows;

		if (tab == 0)
		{
			rows.push_back(PressRow(watch ? "ON AIR" : "KICK OFF", watch ? "Sit back. Pause any time to turn anything." : "Everything else can wait: rules, weather and sliders can be changed in the middle of the match, too.", [this] { Start(); }, true));
			rows.push_back(Options::ToRows(Options::Presets(session.Rules, session.Tune, session.PresetIndex, [] {})).front());
			rows.back().Detail = session.PresetIndex >= 0 ? Presets()[static_cast<std::size_t>(session.PresetIndex)].Text : "Your own rules and sliders. Pick one of the ready-made kinds to start over.";
			rows.push_back(Choice("Stadium", "", StadiumCount + 1, [&session] { return session.Stadium + 1; }, [&session](int i) { session.Stadium = i - 1; },
				[&session](int i) { return i == 0 ? std::string("HOME GROUND") : Kit::Upper(GetStadium(i - 1).Name); }));
			const int ground = session.Stadium < 0 ? static_cast<int>(GetTeam(session.Home).Home) : session.Stadium;
			rows.back().Detail = std::string(GetStadium(ground).Name) + ", " + GetStadium(ground).Place + ". " + GetStadium(ground).Text;

			if (!watch)
			{
				rows.push_back(Choice("Your part", "Play it yourself, or stand on the touchline: the computer plays your side and you give the orders from the pause screen.", 2,
					[&session] { return session.Manager ? 1 : 0; }, [&session](int i) { session.Manager = i != 0; }, [](int i) { return std::string(i ? "MANAGER" : "PLAYER"); }));
				rows.push_back(Choice("You attack", "The home side attacks to the right.", 2, [&session] { return session.PlayerAway ? 1 : 0; },
					[&session](int i)
					{
						if (session.PlayerAway != (i != 0))
						{
							std::swap(session.Home, session.Away);
							session.PlayerAway = i != 0;
						}
					},
					[](int i) { return std::string(i ? "LEFT, AWAY" : "RIGHT, AT HOME"); }));
			}

			rows.push_back(Header("CHANGED MOST"));
			const Options::List rules = Options::Rules(session.Rules, touched);
			const Options::List tuning = Options::Sliders(session.Tune, sliderSide, { "", "", "" }, SliderGroup::Match, touched);

			for (const Options::List* from : { &rules, &tuning })
			{
				for (const Options::Option& option : *from)
				{
					// What is changed most, out here as well.
					if (option.Label == "Length" || option.Label == "Extras" || option.Label == "Players a side" || option.Label == "AI difficulty" || option.Label == "Game speed" || option.Label == "Lawless")
					{
						rows.push_back(Options::ToRows({ option }).front());
					}
				}
			}
		}
		else if (tab == 1)
		{
			rows = Options::ToRows(Options::Rules(session.Rules, touched));
		}
		else if (tab == 2)
		{
			rows = Options::ToRows(Options::Sky(session.Sky, [] {}));
		}
		else
		{
			const bool home = !session.PlayerAway;
			std::array<std::string, 3> names{ home ? "YOU" : "THEM", home ? "THEM" : "YOU", "BOTH SIDES" };

			if (watch)
			{
				names[0] = Kit::Upper(GetTeam(sides[0]).Name);
				names[1] = Kit::Upper(GetTeam(sides[1]).Name);
			}

			rows = Options::SliderPage(session.Tune, sliderSide, names, sliderGroup, touched, [this](SliderGroup group) { OpenSection(group); });
		}

		List(std::move(rows), tab == 1 || tab == 2 || (tab == 3 && sliderGroup != SliderGroup::Count) ? 1 : tab == 3 ? sectionRow : 0);

		// Who meets whom, small.
		(*ui)->SetVisible("Meeting", true);

		for (const int t : { 0, 1 })
		{
			const std::string side = t == 0 ? "Meeting/Home/" : "Meeting/Away/";
			const int team = sides[static_cast<std::size_t>(t)];
			PaintCrest(ui->GetView(), side + "Crest", team);
			(*ui)->SetText(side + "Captain", Kit::Upper(GetTeam(team).Captain));
		}

		SetupLegend();
	}

	void StrikersMenu::OpenSection(SliderGroup group)
	{
		sectionRow = group == SliderGroup::Count ? static_cast<int>(sliderGroup) : sectionRow;
		sliderGroup = group;
		keepRow = false;
		rebuild = true;
		still = nudge = false;
	}

	void StrikersMenu::SetupLegend()
	{
		std::vector<PromptRow::Item> items{ { Button::Confirm, "SELECT" }, { Button::Extra, "AS USUAL" }, { Button::PageLeft, "SECTION", true }, { Button::Back, "BACK" } };

		if (input.UsingGamepad()) // On the keyboard Escape is both.
		{
			items.push_back({ Button::Pause, purpose == Purpose::Watch ? "ON AIR" : "KICK OFF" });
		}

		Legend(std::move(items));
	}

	// --- The cup. ---------------------------------------------------------------------------

	void StrikersMenu::BuildCupSetup()
	{
		Session& session = CurrentSession();
		static bool watchOnly = false;
		showcase.Show(*this, session.Home);
		Open("MenuShort");
		Heading("A NEW CUP");
		(*ui)->SetVisible("Best run", false);
		std::vector<Row> rows;
		rows.push_back(PressRow("BEGIN", session.Cup.Running() && !session.Cup.Finished() ? "The cup you are in ends here." : "The draw, then the first round.",
			[this, &session]
			{
				session.Cup.Start(cupFormat, watchOnly ? -1 : session.Home, NewSeed());
				session.CupFixture = -1;
				SaveSession();
				Sound("go");
				Go(Page::Board);
			},
			true));
		rows.push_back(Choice("Format", FormatTexts[static_cast<int>(cupFormat)], 4, [this] { return static_cast<int>(cupFormat); }, [this](int i) { cupFormat = static_cast<CupFormat>(i); },
			[](int i) { return std::string(FormatNames[i]); }));
		rows.push_back(Choice("Your part", "Lead a side through it, or only watch: every match can be.", 2, [] { return watchOnly ? 1 : 0; }, [](int i) { watchOnly = i != 0; },
			[](int i) { return std::string(i ? "ONLY WATCH" : "TAKE PART"); }));
		Row side = PressRow("Captain", "Whose side is yours.", [this] { purpose = Purpose::Cup, Go(Page::Side); });
		side.Value = [&session] { return Kit::Upper(GetTeam(session.Home).Captain); };
		side.Off = [] { return watchOnly; };
		rows.push_back(std::move(side));
		rows.push_back(Choice("Minutes a match", "Real ones. The other rules are those of the last match you set up.", 11, [&session] { return std::min(session.CupMinutes, 10); }, [&session](int i) { session.CupMinutes = i; },
			[](int i) { return i == 0 ? std::string("AS IN THE RULES") : std::to_string(i) + " MIN"; }));
		rows.push_back(Choice("Your seat", "Play it yourself, or manage from the touchline.", 2, [&session] { return session.Manager ? 1 : 0; }, [&session](int i) { session.Manager = i != 0; },
			[](int i) { return std::string(i ? "MANAGER" : "PLAYER"); }));
		rows.back().Off = [] { return watchOnly; };
		List(std::move(rows));
		Legend({ { Button::Confirm, "SELECT" }, { Button::Back, "BACK" } });
	}

	void StrikersMenu::BuildBoard()
	{
		Session& session = CurrentSession();
		Tournament& cup = session.Cup;

		if (!cup.Running())
		{
			page = Page::CupSetup;
			BuildCupSetup();
			return;
		}

		showcase.Show(*this, cup.Finished() ? cup.Champion() : cup.Player() >= 0 ? cup.Player() : session.Home);
		Open("MenuCup");
		Heading(cup.Finished() ? "IT IS OVER" : cup.RoundName(cup.Round()));
		fixtures = cup.Current();
		const int own = cup.PlayerFixture();
		const bool waits = own >= 0 && !cup.Fixtures()[static_cast<std::size_t>(own)].Played;
		const Boards::Names names = narrow ? Boards::Names::Last : Boards::Names::Whole;
		std::vector<Row> rows;

		if (cup.Finished())
		{
			rows.push_back(PressRow("A NEW CUP", "", [this] { Go(Page::CupSetup); }, true));
		}
		else if (cup.RoundDone())
		{
			rows.push_back(PressRow("ON TO THE NEXT ROUND", "",
				[this, &cup]
				{
					cup.Advance();

					if (cup.Finished() && cup.Player() >= 0 && cup.Champion() == cup.Player())
					{
						++GetCareer().Cups;
						GetCareer().CupsWith |= 1u << cup.Champion();
					}

					SaveSession();
					rebuild = true;
				},
				true));

			if (cup.Round() + 1 >= cup.RoundCount())
			{
				rows.back().Label = "TO THE CEREMONY";
			}
		}
		else if (waits)
		{
			rows.push_back(PressRow("PLAY", "", [this, own] { PlayFixture(own); }, true));
			const Fixture& fixture = cup.Fixtures()[static_cast<std::size_t>(own)];
			const int other = fixture.Home == cup.Player() ? fixture.Away : fixture.Home;
			rows.back().Value = [other] { return "AGAINST " + Kit::Upper(GetTeam(other).Name); };
		}
		else
		{
			rows.push_back(PressRow("PLAY THE REST OUT NOW", "",
				[this]
				{
					if (day)
					{
						day->Hurry();
					}
				},
				true));
		}

		if (!cup.Finished())
		{
			rows.push_back(Header("THIS ROUND"));

			for (const int index : fixtures)
			{
				const Fixture& fixture = cup.Fixtures()[static_cast<std::size_t>(index)];
				Row row;
				row.Label = Boards::SideName(fixture.Home, names) + "  V  " + Boards::SideName(fixture.Away, names);
				row.Value = [this, index, &cup]
				{
					const Fixture& now = cup.Fixtures()[static_cast<std::size_t>(index)];

					if (now.Played)
					{
						return std::to_string(now.HomeGoals) + " - " + std::to_string(now.AwayGoals) + (now.SuddenDeath ? "  SD" : "  FT");
					}

					for (int c = 0; day && c < day->Count(); ++c)
					{
						if (const MatchDay::Channel info = day->Info(c); info.Fixture == index)
						{
							return std::to_string(info.Score[0]) + " - " + std::to_string(info.Score[1]) + "  " + (info.Half >= 3 ? std::string("SD") : Kit::Minute(info.Minute));
						}
					}

					return std::string(index == cup.PlayerFixture() ? "PLAY" : "WATCH");
				};
				row.Press = [this, index, &cup]
				{
					if (!cup.Fixtures()[static_cast<std::size_t>(index)].Played)
					{
						PlayFixture(index);
					}
				};
				rows.push_back(std::move(row));
			}

			rows.push_back(Header("THE CUP"));
			rows.push_back(PressRow("START ANOTHER ONE", "", [this] { Go(Page::CupSetup); }));
		}

		List(std::move(rows));
		FillStandings();

		if (cup.Finished() && fresh)
		{
			Sound("trophy");
			(*ui)->Play("Crowned");
			ThrowConfetti();
		}

		// The others play on by themselves once there is nothing of our own to wait for.
		if (!cup.Finished() && !cup.RoundDone() && !waits && !day)
		{
			day = std::make_unique<MatchDay>();
			Session one = session;
			one.Mode = PlayMode::Cup;
			one.Autopilot = true; // Nobody plays these.

			for (const int index : fixtures)
			{
				if (!cup.Fixtures()[static_cast<std::size_t>(index)].Played)
				{
					one.CupFixture = index;
					day->Add(index, MakeSetup(one));
				}
			}

			day->Begin(-1);
		}

		Legend({ { Button::Confirm, "SELECT" }, { Button::Back, "BACK" } });
	}

	// Where everybody stands.
	void StrikersMenu::FillStandings()
	{
		const Tournament& cup = CurrentSession().Cup;
		Engine::UiView& view = ui->GetView();
		const bool over = cup.Finished();
		const bool league = cup.Format() == CupFormat::League;
		const bool groups = cup.Format() == CupFormat::GroupsThenKnockout && cup.Round() < 3 && !over;
		const bool tree = !league && !groups;
		const auto scorers = cup.TopScorers(3);
		const Boards::Names names = narrow ? Boards::Names::Last : Boards::Names::Whole;
		view.SetVisible("Crown", over);
		view.SetVisible("League", league && !over);
		view.SetVisible("Final league", league && over);
		view.SetVisible("Groups", groups);
		view.SetVisible("Tree", tree && !over);
		view.SetVisible("Final tree", tree && over);

		if (over)
		{
			const std::uint32_t colour = Kit::TeamColour(cup.Champion());
			const std::string champion = Kit::Upper(GetTeam(cup.Champion()).Name);
			view.SetText("Of what/Text", league ? "WIN THE LEAGUE" : "WIN THE CUP");

			for (const bool one : { false, true })
			{
				const std::string name = one ? "Long champion" : "Champion";
				view.SetVisible(name, one == (champion.size() > 12));
				Paint(view, name, Art::Piece::Strip, colour);
				view.SetText(name + "/Text", champion);
				view.SetTextColor(name + "/Text", Rgb(Kit::OnColour(colour)));
			}
		}

		if (league)
		{
			Boards::FillTable(view, over ? "Final league/" : "League/", cup, -1, "THE TABLE", names);
		}
		else if (groups)
		{
			view.Repeat("Groups/Group", 4);

			for (int g = 0; g < 4; ++g)
			{
				Boards::FillTable(view.GetRow("Groups/Group", static_cast<std::size_t>(g)), "", cup, g, std::string("GROUP ") + static_cast<char>('A' + g), names);
			}
		}
		else
		{
			Boards::FillBracket(view, over ? "Final tree" : "Tree", cup, cup.Format() == CupFormat::Knockout4 ? names : narrow ? Boards::Names::Short : Boards::Names::Last);
			view.SetVisible("Scorers", !scorers.empty());
			view.Repeat("Scorers/Scorer", scorers.size());

			for (std::size_t i = 0; i < scorers.size(); ++i)
			{
				Engine::UiView& row = view.GetRow("Scorers/Scorer", i);
				PaintCrest(row, "Crest", scorers[i].Team);
				row.SetText("Name", Kit::Upper(PlayerName(scorers[i].Team, scorers[i].Slot)));
				row.SetText("Goals", std::to_string(scorers[i].Goals));
			}
		}
	}

	// Paper, for whoever has just won it: every scrap falls its own way.
	void StrikersMenu::ThrowConfetti()
	{
		const Tournament& cup = CurrentSession().Cup;
		const std::uint32_t colours[] = { Kit::TeamColour(cup.Champion()), Kit::Hex(GetTeam(cup.Champion()).Accent), Kit::Paper, Kit::Lime };
		const auto in = (*ui)->Find("Confetti");
		std::uint32_t dice = 77u;
		const auto roll = [&dice](float most)
		{
			dice = dice * 1664525u + 1013904223u;
			return most * static_cast<float>(dice >> 16) / 65536.0f;
		};

		if (!in)
		{
			return;
		}

		confetti.Use(*GetRenderServices()->Ui, ui->GetDocument());

		for (int i = 0; i < 90; ++i)
		{
			Kit::Style scrap = Kit::At(0.0f, -40.0f, 8.0f + roll(12.0f), 10.0f + roll(16.0f));
			scrap.AnchorMin = scrap.AnchorMax = { roll(1.0f), 0.0f };
			scrap.Background = Swim::UI::UiSrgbHex(colours[i % 4]);
			Swim::UI::UiTweenDesc fall;
			fall.Seconds = 2.4f + roll(2.2f);
			fall.Delay = roll(3.0f);
			fall.Ease = Swim::UI::UiEase::Linear;
			confetti.Doc().Tween(confetti.Box(in, scrap), { .Translate = Swim::UI::UiPoint{ roll(300.0f) - 150.0f, 1200.0f } }, fall);
		}
	}

	void StrikersMenu::UpdateBoard(float realDt)
	{
		if (const float width = SizeOf(*ui, "Standings").x; width > 0.0f && (width < 750.0f) != narrow)
		{
			narrow = !narrow;
			keepRow = rebuild = still = true;
			return;
		}

		if (!day)
		{
			return;
		}

		Tournament& cup = CurrentSession().Cup;
		day->Advance(realDt * 14.0f);
		(void)day->TakeFlashes();
		boardWait -= realDt;

		if (day->OthersOver())
		{
			for (int c = 0; c < day->Count(); ++c)
			{
				cup.Report(day->Info(c).Fixture, day->Result(c));
			}

			day.reset();
			SaveSession();
			Sound("select");
			keepRow = false;
			rebuild = still = true;
		}
		else if (boardWait <= 0.0f)
		{
			boardWait = 0.2f;
			list.Refresh();
		}
	}

	// --- Training. --------------------------------------------------------------------------

	void StrikersMenu::BuildArena()
	{
		Session& session = CurrentSession();
		purpose = Purpose::Arena;
		showcase.Show(*this, session.Home);
		Open("MenuShort");
		Heading("THE ARENA");
		std::vector<Row> rows;
		rows.push_back(PressRow("START", "No clock, no score that counts. Stay as long as you like.", [this] { Start(); }, true));
		rows.push_back(Choice("Drill", DrillTexts[static_cast<int>(session.Drill)], 4, [&session] { return static_cast<int>(session.Drill); }, [&session](int i) { session.Drill = static_cast<ArenaDrill>(i); },
			[](int i) { return std::string(DrillNames[i]); }));
		Row side = PressRow("Captain", "Who trains.", [this] { Go(Page::Side); });
		side.Value = [&session] { return Kit::Upper(GetTeam(session.Home).Captain); };
		rows.push_back(std::move(side));
		rows.push_back(Choice("Stadium", "Where.", StadiumCount + 1, [&session] { return session.Stadium + 1; }, [&session](int i) { session.Stadium = i - 1; },
			[](int i) { return i == 0 ? std::string("HOME GROUND") : Kit::Upper(GetStadium(i - 1).Name); }));
		List(std::move(rows));

		const int best = GetCareer().ArenaBest;
		(*ui)->SetVisible("Best run", best > 0);
		(*ui)->SetText("Best run", "BEST RUN  " + std::to_string(best));
		Legend({ { Button::Confirm, "SELECT" }, { Button::Back, "BACK" } });
	}

	// --- Settings. --------------------------------------------------------------------------

	void StrikersMenu::BuildSettings()
	{
		showcase.Show(*this, CurrentSession().Home);
		Open(tab == 4 ? "MenuControls" : "MenuList");
		Heading("SETTINGS", { "GAME", "GRAPHICS", "AUDIO", "MUSIC", "CONTROLS" });

		if (tab == 4)
		{
			if (fresh)
			{
				binds.Build(*this, *ui);
			}

			hasBinds = true;
			std::vector<PromptRow::Item> items;

			for (const auto& [what, text] : BindList::Prompts())
			{
				items.push_back({ what, text });
			}

			items.push_back({ Button::PageLeft, "SECTION", true });
			items.push_back({ Button::Back, "BACK" });
			Legend(std::move(items));
			return;
		}

		std::vector<Row> rows;

		if (tab == 0)
		{
			rows = Options::ToRows(Options::Game([] {}));
		}
		else if (tab == 1)
		{
			rows = Options::Graphics();
		}
		else if (tab == 2)
		{
			rows = Options::Audio(*this);
		}
		else
		{
			rows = Options::ToRows(Options::Music(*this, [] {}));
			Row choose = PressRow("Folder", "Where the songs are: " + Folder(), [this] { BeginFolder(); });
			choose.Value = []
			{
				const std::string path = Folder();
				return path.size() > 34 ? "..." + path.substr(path.size() - 32) : path;
			};
			rows.push_back(std::move(choose));
		}

		(*ui)->SetVisible("Meeting", false);
		List(std::move(rows));
		Legend({ { Button::Confirm, "CHANGE" }, { Button::PageLeft, "SECTION", true }, { Button::Back, "BACK" } });
	}

	// --- How to play. -----------------------------------------------------------------------

	void StrikersMenu::BuildHelp()
	{
		constexpr const char* pages[] = { "HelpBasics", "HelpTricks", "HelpPowers", "HelpCaptains" };
		showcase.Show(*this, CurrentSession().Home);
		Open(pages[std::clamp(tab, 0, 3)]);
		Heading("HOW TO PLAY", { "BASICS", "TRICKS", "POWER-UPS", "CAPTAINS" });
		Legend({ { Button::PageLeft, "SECTION", true }, { Button::Back, "BACK" } });
		const bool pad = input.UsingGamepad();
		Engine::UiView& view = ui->GetView();
		// One element in the left column, one in the right, or all of the left ones first.
		const auto row = [&view](const std::string& name, int count, int i, bool across) -> Engine::UiView&
		{
			const int each = (count + 1) / 2;
			view.Repeat("Left/" + name, static_cast<std::size_t>(each));
			view.Repeat("Right/" + name, static_cast<std::size_t>(count - each));
			const bool right = across ? i % 2 != 0 : i >= each;
			return view.GetRow((right ? "Right/" : "Left/") + name, static_cast<std::size_t>(across ? i / 2 : i % each));
		};

		// The keys are drawn as they are bound now.
		if (fresh)
		{
			keys.Use(*GetRenderServices()->Ui, ui->GetDocument());
			drawnKeys.clear();
		}

		for (Kit::Node& node : drawnKeys)
		{
			keys.Remove(node);
		}

		drawnKeys.clear();
		const auto draw = [&](Swim::UI::UiNodeId in, Button what, float size)
		{
			if (in)
			{
				drawnKeys.push_back(MakeGlyph(keys, in, what, pad, size));
			}
		};

		if (tab == 0)
		{
			for (const auto& [name, what] : { std::pair{ "Shoot", Button::Shoot }, { "Pass", Button::Pass }, { "Through", Button::Through }, { "Chip", Button::Chip }, { "Driven", Button::Driven }, { "Tackle", Button::Tackle },
					 { "Move", Button::Ability }, { "Power", Button::Power } })
			{
				draw(view.Find(std::string(name) + "/Key"), what, 52.0f);
			}
		}
		else if (tab == 1)
		{
			struct Trick
			{
				SkillMove Move;
				const char* How;
				const char* Text;
				bool Close;
				Button Held = Button::Close;
				const char* Name = nullptr; // Those that are no SkillMove.
			};

			constexpr Trick tricks[] = {
				{ SkillMove::HeelFlick, "FORWARD", "Past the defender with the heel.", false },
				{ SkillMove::Nutmeg, "FORWARD, DEFENDER AHEAD", "Through the legs, collected behind.", false },
				{ SkillMove::Rainbow, "FORWARD", "Over your head and theirs.", true },
				{ SkillMove::BodyFeint, "HALF FORWARD", "Lean one way, go the other.", false },
				{ SkillMove::HeelToHeel, "HALF FORWARD", "Heel to heel, and away.", true },
				{ SkillMove::StepOver, "SIDEWAYS", "A flick on the run.", false },
				{ SkillMove::ElasticoOut, "SIDEWAYS", "Out, and snapped back in.", true },
				{ SkillMove::WallPop, "TOWARDS THE BOARDS", "Off the wall and round them.", false },
				{ SkillMove::Roulette, "HALF BACK", "A full turn over the ball.", false },
				{ SkillMove::DragBack, "BACK", "The sole pulls it out of reach.", false },
				{ SkillMove::Scoop, "BACK", "Lifts it over a slide.", true },
				{ SkillMove::AroundWorld, "BACK, STANDING", "Pure showing off.", true },
				{ SkillMove::None, "FORWARD", "Far ahead, and after it. Only with room.", false, Button::Sprint, "Knock-on" },
				{ SkillMove::None, "ANY WAY, OR AS A BALL COMES", "Up, to volley.", false, Button::Chip, "Flick up" },
			};
			const int count = static_cast<int>(std::size(tricks));

			for (int i = 0; i < count; ++i)
			{
				const Trick& trick = tricks[i];
				Engine::UiView& one = row("Trick", count, i, false);
				one.SetText("Name", Kit::Upper(trick.Name ? trick.Name : SkillName(trick.Move)));
				one.SetText("Text", std::string(trick.How) + ".  " + trick.Text);

				if (trick.Close || trick.Name)
				{
					draw(one.Find("Keys"), trick.Held, 42.0f);
				}

				draw(one.Find("Keys"), Button::Skill, 48.0f);
			}
		}
		else if (tab == 2)
		{
			const int count = static_cast<int>(PowerUp::Count) - 1;

			for (int i = 0; i < count; ++i)
			{
				const auto power = static_cast<PowerUp>(i + 1);
				Engine::UiView& one = row("Power", count, i, true);
				Paint(one, "Icon", Art::PowerIcon(power), power == PowerUp::WreckingBall ? Kit::Red : Kit::Amber);
				one.SetText("Name", Kit::Upper(PowerName(power)));
				one.SetText("Text", PowerText(power));
			}
		}
		else
		{
			for (int i = 0; i < TeamCount; ++i)
			{
				const TeamInfo& team = GetTeam(i);
				Engine::UiView& one = row("Captain", TeamCount, i, true);
				PaintCrest(one, "Crest", i);
				one.SetText("Head/Name", Kit::Upper(team.Captain));
				Paint(one, "Head/Icon", Art::AbilityIcon(team.Ability), Kit::Hex(team.Accent));
				one.SetText("Head/Move", Kit::Upper(team.AbilityName));
				one.SetText("Text", team.AbilityText);
			}
		}
	}

	// --- The music folder. ------------------------------------------------------------------

	void StrikersMenu::BeginFolder()
	{
		const auto field = (*folder)->Find("Folder");

		if (!field)
		{
			return;
		}

		editing = true;
		folder->SetVisible(true);
		folder->SetInteractive(true);
		(*folder)->SetText("Folder", ""); // It may have been typed in since.
		(*folder)->SetText("Folder", Folder());
		folder->GetDocument()->SetEditable(field, true);
		folder->GetDocument()->Focus(field);
	}

	void StrikersMenu::EndFolder(bool keep)
	{
		editing = false;
		folder->SetVisible(false);
		folder->SetInteractive(false);
		folder->GetDocument()->Focus({});

		if (keep)
		{
			std::string text = folder->GetDocument()->GetText((*folder)->Find("Folder"));
			std::erase(text, '"'); // From a pasted path.

			if (auto* commands = GetServices().Commands)
			{
				if (auto* variable = commands->FindVariable("strikers_music_folder"))
				{
					variable->SetString(text);
				}
			}

			music.Enter(*this, Place::Menu);
			rowOf[static_cast<std::size_t>(page)] = list.Selected();
			keepRow = rebuild = still = nudge = true;
		}
	}

	// --- Every frame. -----------------------------------------------------------------------

	void StrikersMenu::Update(double)
	{
		const Engine::GameGraphics::FrameScope graphics(*this, true);
		const float realDt = static_cast<float>(GetTime().RealDelta);
		time += realDt;
		Engine::ScreenSwipe::Update(*this, realDt);
		Art::Update(*this);

		if (++shownFor >= 3 && ((Art::Ready() && showcase.Ready(*this)) || shownFor > 90))
		{
			Engine::ScreenSwipe::Arrive(*this);
		}


		if (folder)
		{
			ui->Update(realDt);
			folder->Update(realDt);
			keys.Update();
		}

		music.Update(Place::Menu, realDt);
		showcase.Update(*this, realDt, page == Page::Main || page == Page::CupSetup || page == Page::Arena ? Showcase::Shot::Title : page == Page::Side || page == Page::Opponent ? Showcase::Shot::Pick : Showcase::Shot::Quiet);

		if (!folder || leaving)
		{
			return;
		}

		if (editing)
		{
			if (const auto* raw = GetInputSystem())
			{
				if (raw->IsKeyTriggered(Swim::Platform::KeyCode::Enter))
				{
					EndFolder(true);
				}
				else if (raw->IsKeyTriggered(Swim::Platform::KeyCode::Escape))
				{
					EndFolder(false);
				}
			}

			return;
		}

		input.Poll(*this, realDt);

		if (page == Page::Side || page == Page::Opponent)
		{
			(*ui)->SetVisible("Stand-in", !Cast::Ready(ShownAs(Picked()), 1));
		}

		// What was hung up before the art was there.
		if (!artThere && Art::Ready())
		{
			rowOf[static_cast<std::size_t>(page)] = hasList ? list.Selected() : 0;
			keepRow = rebuild = still = true;
		}

		if (page == Page::Board)
		{
			UpdateBoard(realDt);
		}

		// Pages with keys on them are drawn for the other device: but not under a click.
		released = GetInputSystem() && !StrikersInput::DownNow(*this, false) ? released + 1 : 0;

		if (page == Page::Setup)
		{
			SetupLegend();
		}
		else if (page == Page::Help && promptStamp != PromptStamp() && released > 3)
		{
			rebuild = still = true;
		}

		if (hasBinds)
		{
			const bool busy = binds.Busy();

			if (!busy && clickedPrompt >= 0)
			{
				binds.Ask(static_cast<Button>(clickedPrompt));
			}

			switch (binds.Update(*this, input, realDt))
			{
			case BindList::Did::Moved:
				Sound("move");
				break;
			case BindList::Did::Changed:
			case BindList::Did::Pressed:
				Sound("select");
				break;
			case BindList::Did::Refused:
				Sound("error");
				break;
			case BindList::Did::Nothing:
				break;
			}

			if (busy || binds.Busy())
			{
				// Whatever is pressed now is meant for it.
				clickedTab = clickedPrompt = -1;
				legend.Set(prompts, input.UsingGamepad());
				return;
			}
		}

		const auto pressed = [&](Pad pad, Button prompt) { return input.Pressed(pad) || clickedPrompt == static_cast<int>(prompt); };
		const int toTab = std::exchange(clickedTab, -1);

		if (toTab >= 0)
		{
			Turn(toTab - tab);
		}
		else if (!tabs.empty() && (input.Pressed(Pad::PageLeft) || pressed(Pad::PageRight, Button::PageLeft)))
		{
			Turn(input.Pressed(Pad::PageLeft) ? -1 : 1);
		}
		else if (pressed(Pad::Back, Button::Back))
		{
			Back();
		}
		else if (page == Page::Setup && input.UsingGamepad() && pressed(Pad::Pause, Button::Pause))
		{
			Start();
		}
		else if (page == Page::Side || page == Page::Opponent)
		{
			const int now = Picked();
			const int clicked = std::exchange(clickedTeam, -1);
			int next = now;

			if (input.Pressed(Pad::Left) || input.Pressed(Pad::Right))
			{
				next = (now + (input.Pressed(Pad::Left) ? TeamCount - 1 : 1)) % TeamCount;
			}
			else if (pressed(Pad::Extra, Button::Extra))
			{
				next = (now + 1 + static_cast<int>(NewSeed() / 128u % static_cast<unsigned>(TeamCount - 1))) % TeamCount;
			}
			else if (clicked >= 0)
			{
				if (clicked == now)
				{
					Confirm(); // A second click takes it.
				}

				next = clicked;
			}
			else if (pressed(Pad::Confirm, Button::Confirm))
			{
				Confirm();
			}

			if (next != now)
			{
				Sound("move");
				PickTeam(next, now);
			}
		}
		else if (hasList)
		{
			const float wheel = GetInputSystem() ? GetInputSystem()->GetMouseScrollDelta() : 0.0f;

			switch (list.Update(input, wheel))
			{
			case RowList::Did::Moved:
				Sound("move");
				break;
			case RowList::Did::Changed:
				Sound("move");

				// Rows whose explanation, or whose neighbours, depend on it.
				if ((page == Page::Setup && tab == 0) || page == Page::CupSetup || page == Page::Arena)
				{
					keepRow = rebuild = still = true;
					rowOf[static_cast<std::size_t>(page)] = list.Selected();
				}

				break;
			case RowList::Did::Pressed:
				if (!leaving)
				{
					Sound("select");
				}

				break;
			case RowList::Did::Nothing:
				break;
			}
		}

		clickedPrompt = -1;

		if (rebuild && !leaving)
		{
			Build();
		}

		ShowDetail();
		legend.Set(prompts, input.UsingGamepad());
	}

	int StrikersMenu::Exit()
	{
		// Not our doing: a graphics profile rebuilt the device, and the scene comes straight back.
		if (!leaving && page == Page::Settings)
		{
			constexpr const char* tabs[] = { "game", "graphics", "audio", "music", "controls" };
			const std::string asked = TakeMenuPage(); // Of the console: somebody wants another page.
			SetMenuPage(asked.empty() ? tabs[std::clamp(tab, 0, 4)] : asked);
			cameBackTo = asked.empty() && hasList ? list.Selected() : -1;
		}

		SaveSession();
		day.reset();
		showcase.Destroy(*this);
		list = {};
		legend = {};
		binds = {};
		keys.Reset();
		confetti.Reset();
		ui.reset();
		folder.reset();
		shown.clear();
		hasList = hasBinds = false;
		look.Leave(*this);
		return 0;
	}

} // namespace SuperStrikers
