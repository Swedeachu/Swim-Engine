#include "Ui/StrikersPause.h"

#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "StrikersSession.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersLook.h"
#include "Ui/StrikersOptions.h"
#include "StrikersGraphics.h"

#include <string>
#include <utility>
#include <vector>

namespace SuperStrikers
{

	using Options::Header;
	using Options::PressRow;
	using Swim::UI::UiEvent;
	using Swim::UI::UiEventKind;

	namespace
	{

		void PlayFor(Engine::Scene& scene, BindList::Did did)
		{
			switch (did)
			{
			case BindList::Did::Moved:
				Kit::PlayUi(scene, "move");
				break;
			case BindList::Did::Changed:
			case BindList::Did::Pressed:
				Kit::PlayUi(scene, "select");
				break;
			case BindList::Did::Refused:
				Kit::PlayUi(scene, "error");
				break;
			case BindList::Did::Nothing:
				break;
			}
		}

		constexpr const char* KeysOf[] = {
			"W S  SELECT      Q E  SECTION      ENTER  CONFIRM      ESC  RESUME",
			"W S  SELECT      A D  ADJUST      Q E  SECTION      ESC  RESUME",
		};
		constexpr const char* ButtonsOf[] = {
			"D-PAD  SELECT      LB / RB  SECTION      A  CONFIRM      B  RESUME",
			"D-PAD  SELECT      LEFT / RIGHT  ADJUST      LB / RB  SECTION      B  RESUME",
		};

	} // namespace

	void StrikersPause::Build(Engine::Scene& scene, int home, int away, int playerSide, Hooks given)
	{
		Reset();
		hooks = std::move(given);
		side = -1;
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		const std::uint32_t colour = Kit::TeamColour(playerSide == 1 ? away : home);
		accent = Kit::Brightness(colour) > 0.3f ? colour : Kit::Lime;
		title = Kit::Upper(std::string(GetTeam(home).Short) + " V " + GetTeam(away).Short);
		Session& session = CurrentSession();

		// The match.
		{
			Page page{ "MATCH" };
			page.Rows.push_back(PressRow("Resume", "Back to it.", [this, at = &scene] { Close(*at); }));

			if (hooks.Replay)
			{
				page.Rows.push_back(PressRow("See that again", "The last few seconds once more.",
					[this, at = &scene]
					{
						Close(*at);
						hooks.Replay();
					}));
			}

			if (hooks.Restart)
			{
				page.Rows.push_back(PressRow("Start again", "The same match from the first whistle.",
					[this, at = &scene]
					{
						Close(*at);
						hooks.Restart();
					}));
			}

			if (hooks.Managed && playerSide >= 0)
			{
				page.Rows.push_back(Options::Choice("Be the manager", "The computer plays your side, you give the orders on the page TACTICS. Change over whenever you like.", 2,
					[&session] { return session.Manager ? 1 : 0; },
					[this, &session](int choice)
					{
						session.Manager = choice != 0;
						hooks.Managed(session.Manager);
					},
					[](int choice) { return std::string(choice ? "ON" : "OFF"); }));
			}

			for (RowList::Row& row : Options::ToRows(Options::Game([] {})))
			{
				page.Rows.push_back(std::move(row));
			}

			page.Rows.push_back(PressRow("Leave the match", session.Mode == PlayMode::Cup ? "Back to the cup. This match is not counted: it can be played again." : "Back to the menu.",
				[this, at = &scene]
				{
					Close(*at);

					if (hooks.Quit)
					{
						hooks.Quit();
					}
				}));
			pages.push_back(std::move(page));
		}

		// Whose sliders: by what they are to the person, or by name when there is none.
		{
			std::array<std::string, 3> names{ Kit::Upper(GetTeam(home).Short), Kit::Upper(GetTeam(away).Short), "BOTH SIDES" };

			if (playerSide >= 0)
			{
				names[static_cast<std::size_t>(playerSide)] = "YOU";
				names[static_cast<std::size_t>(1 - playerSide)] = "THEM";
			}

			Page page{ "SLIDERS", true };
			group = SliderGroup::Count;
			makeSliders = [this, &session, names]
			{
				return Options::SliderPage(session.Tune, side, names, group,
					[this, &session]
					{
						session.PresetIndex = -1;

						if (hooks.Tuned)
						{
							hooks.Tuned(session.Tune);
						}
					},
					[this](SliderGroup next) { groupAsked = next; });
			};
			page.Rows = makeSliders();
			slidersPage = static_cast<int>(pages.size());
			pages.push_back(std::move(page));
		}

		{
			Page page{ "RULES", true };
			page.Rows = Options::ToRows(
				Options::Rules(
					session.Rules,
					[this, &session]
					{
						session.PresetIndex = -1;

						if (hooks.Ruled)
						{
							hooks.Ruled(session.Rules);
						}
					},
					true));
			pages.push_back(std::move(page));
		}

		{
			Page page{ "WEATHER", true };
			page.Rows = Options::ToRows(
				Options::Sky(session.Sky,
					[this, &session]
					{
						if (hooks.Weathered)
						{
							hooks.Weathered(session.Sky);
						}
					}));
			pages.push_back(std::move(page));
		}

		if (hooks.GetStyle && hooks.SetStyle)
		{
			Page page{ "TACTICS", true };

			for (const int t : { 0, 1 })
			{
				// The person's own bench first; the other one only where nobody plays.
				const int team = playerSide == 1 ? 1 - t : t;

				if (playerSide >= 0 && team != playerSide)
				{
					continue;
				}

				page.Rows.push_back(Header(Kit::Upper(GetTeam(team == 0 ? home : away).Name)));

				for (RowList::Row& row : Options::ToRows(Options::Bench([this, team] { return hooks.GetStyle(team); }, [this, team](const Style& style) { hooks.SetStyle(team, style); })))
				{
					page.Rows.push_back(std::move(row));
				}
			}

			pages.push_back(std::move(page));
		}

		pages.push_back({ "MUSIC", false, Options::ToRows(Options::Music(scene, [] {})) });
		pages.push_back({ "GRAPHICS", true, Options::Graphics() });
		pages.push_back({ "AUDIO", false, Options::Audio(scene) });

		{
			Page page{ "CONTROLS", true };

			page.Rows.push_back(PressRow("Change them", "Every key, mouse button and button of a gamepad, two for each thing to do.", [this] { keysAsked = true; }));
			When context = When::Without;

			for (std::size_t i = 0; i < ActCount; ++i)
			{
				const Act act = static_cast<Act>(i);

				if (i == 0 || InfoOf(act).Context != context)
				{
					context = InfoOf(act).Context;
					page.Rows.push_back(Header(GroupName(context)));
				}

				RowList::Row row;
				row.Info = true;
				row.Label = InfoOf(act).Label;
				row.Value = [act] { return BindingText(act, StrikersInput::UsingGamepad()); };
				page.Rows.push_back(std::move(row));
			}

			pages.push_back(std::move(page));
		}
	}

	// --- Up and away. -----------------------------------------------------------------------

	void StrikersPause::Open(Engine::Scene& scene)
	{
		if (screen || pages.empty())
		{
			return;
		}

		screen = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/Pause.swimprefab");
		input = {}; // What is held now is not a fresh press for the screen.
		clickedTab = -1;
		seenPaused = false;
		Engine::UiView& view = screen->GetView();
		view.SetText("Head/Title", title);
		view.SetBackground("Edge", Rgb(accent, 0.9f));
		view.SetBackground("Detail/Rule", Rgb(accent));
		view.Repeat("Tabs/Tab", pages.size());

		for (std::size_t i = 0; i < pages.size(); ++i)
		{
			Engine::UiView& tab = view.GetRow("Tabs/Tab", i);
			tab.SetText("Text", pages[i].Name);
			tab.SetBackground("Here", Rgb(accent));
			Listen(*screen, tab.Find(""), UiEventKind::Click, [this, i](const UiEvent&) { clickedTab = static_cast<int>(i); });
		}

		Turn(0, 0);
		pausedHere = scene.GetExecutionState() == Engine::EngineState::Playing;

		if (pausedHere)
		{
			scene.DispatchCommand("pause");
		}
	}

	void StrikersPause::Close(Engine::Scene& scene)
	{
		if (!screen || closing)
		{
			return;
		}

		closing = true; // A row of its list may have asked: it goes at the end of the update.

		if (std::exchange(pausedHere, false))
		{
			scene.DispatchCommand("resume");
		}
	}

	void StrikersPause::Show(Engine::Scene& scene, int to, int row)
	{
		Open(scene);

		if (screen)
		{
			Turn(to, row);
		}
	}

	void StrikersPause::OpenSection(SliderGroup next)
	{
		const int row = next == SliderGroup::Count ? static_cast<int>(group) : 1;
		group = next;
		pages[static_cast<std::size_t>(slidersPage)].Rows = makeSliders();
		Turn(slidersPage, row);
	}

	void StrikersPause::Turn(int to, int row)
	{
		if (group != SliderGroup::Count && to != slidersPage)
		{
			group = SliderGroup::Count; // Left behind: the sections again, the next time.
			pages[static_cast<std::size_t>(slidersPage)].Rows = makeSliders();
		}

		const int count = static_cast<int>(pages.size());
		page = (to % count + count) % count;
		const Page& now = pages[static_cast<std::size_t>(page)];
		Engine::UiView& view = screen->GetView();

		for (std::size_t i = 0; i < pages.size(); ++i)
		{
			Engine::UiView& tab = view.GetRow("Tabs/Tab", i);
			const bool here = static_cast<int>(i) == page;
			tab.SetVisible("Here", here);
			tab.SetTextColor("Text", Rgb(here ? Kit::Paper : Kit::Chalk));
		}

		const std::uint32_t body = Kit::Mix(Kit::Chalk, Kit::Paper, 0.5f);
		view.SetVisible("List", !now.Long);
		view.SetVisible("Long list", now.Long);
		list.Build(*screen, now.Long ? "Long list" : "List",
			{ body, Kit::Paper, Kit::Dust, body, Kit::Paper, body, Kit::Paper, body, Kit::Lime, accent, accent, Kit::Chalk, Kit::Lime, 0.5f });
		list.Set(now.Rows, row);
		Tell();
	}

	// What the picked row means, and what can be pressed.
	void StrikersPause::Tell()
	{
		Engine::UiView& view = screen->GetView();
		const RowList::Row* row = list.Current();
		view.SetText("Detail/Title", row && !row->Info ? row->Label : pages[static_cast<std::size_t>(page)].Name);
		view.SetText("Detail/Text", row ? row->Detail : std::string());
		view.SetText("Keys", (StrikersInput::UsingGamepad() ? ButtonsOf : KeysOf)[row && row->Adjust ? 1 : 0]);
	}

	bool StrikersPause::Update(Engine::Scene& scene, bool escapeOpens)
	{
		if (keys)
		{
			UpdateKeys(scene);
			return true;
		}

		if (settle > 0)
		{
			// What closed the page with the keys must not close this one as well.
			settle = StrikersInput::AnythingDown(scene) ? 2 : settle - 1;
			escape.Pressed(scene);
			return true;
		}

		const bool escaped = escape.Pressed(scene);

		if (!screen)
		{
			if (escaped && escapeOpens)
			{
				Open(scene);
			}

			return IsOpen();
		}

		const float realDt = static_cast<float>(scene.GetTime().RealDelta);
		screen->Update(realDt);

		if (!closing)
		{
			Handle(scene, escaped, realDt);
		}

		if (std::exchange(keysAsked, false) && !closing)
		{
			OpenKeys(scene);
		}

		if (closing)
		{
			list = {};
			screen.reset();
			closing = false;
			SaveSession();
		}

		return true;
	}

	void StrikersPause::Handle(Engine::Scene& scene, bool escaped, float realDt)
	{
		if (pausedHere)
		{
			const auto state = scene.GetExecutionState();
			seenPaused = seenPaused || state == Engine::EngineState::Paused;

			if (seenPaused && state == Engine::EngineState::Playing)
			{
				pausedHere = false; // Resumed some other way (the console, a hotkey).
				closing = true;
				return;
			}
		}

		input.Poll(scene, realDt);

		if (page == slidersPage && group != SliderGroup::Count && (escaped || input.Pressed(Pad::Back)))
		{
			OpenSection(SliderGroup::Count);
			Kit::PlayUi(scene, "back");
			return;
		}

		if (escaped || input.Pressed(Pad::Back) || input.Pressed(Pad::Pause))
		{
			Close(scene);
			return;
		}

		const RowList::Row* row = list.Current();
		const bool sideways = row && !row->Adjust; // On a row without a value: the next section.
		const int by = (input.Pressed(Pad::PageRight) || (sideways && input.Pressed(Pad::Right)) ? 1 : 0) - (input.Pressed(Pad::PageLeft) || (sideways && input.Pressed(Pad::Left)) ? 1 : 0);

		if (const int clicked = std::exchange(clickedTab, -1); clicked >= 0 || by != 0)
		{
			Turn(clicked >= 0 ? clicked : page + by, 0);
			Kit::PlayUi(scene, "move");
			return;
		}

		const auto* raw = scene.GetInputSystem();

		switch (list.Update(input, raw ? raw->GetMouseScrollDelta() : 0.0f))
		{
		case RowList::Did::Moved:
		case RowList::Did::Changed:
			Kit::PlayUi(scene, "move");
			break;
		case RowList::Did::Pressed:
			Kit::PlayUi(scene, "select");
			break;
		case RowList::Did::Nothing:
			break;
		}

		if (const auto next = std::exchange(groupAsked, std::nullopt); next && screen && !closing)
		{
			OpenSection(*next);
		}

		if (screen && !closing) // A row may have taken all of it away.
		{
			list.Refresh(); // Values that change by themselves, and those that hang on others.
			Tell();
		}
	}

	// --- The page with the keys. ------------------------------------------------------------

	void StrikersPause::OpenKeys(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		asked = -1;
		input = {};
		keys = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/PauseControls.swimprefab");
		binds.Build(scene, *keys);
		legend = {};
		legend.OnClick = [this](Button what) { asked = static_cast<int>(what); };
		legend.Build(scene, *keys, "Prompts", 32.0f);
	}

	void StrikersPause::UpdateKeys(Engine::Scene& scene)
	{
		const float realDt = static_cast<float>(scene.GetTime().RealDelta);
		keys->Update(realDt);
		input.Poll(scene, realDt);
		const bool busy = binds.Busy();
		const int prompt = std::exchange(asked, -1);

		if (!busy && (input.Pressed(Pad::Back) || prompt == static_cast<int>(Button::Back)))
		{
			Kit::PlayUi(scene, "back");
			CloseKeys();
			settle = 2;
			return;
		}

		if (!busy && prompt >= 0)
		{
			binds.Ask(static_cast<Button>(prompt));
		}

		PlayFor(scene, binds.Update(scene, input, realDt));
		std::vector<PromptRow::Item> items;

		for (const auto& [what, text] : BindList::Prompts())
		{
			items.push_back({ what, text });
		}

		items.push_back({ Button::Back, "BACK" });
		legend.Set(std::move(items), StrikersInput::UsingGamepad());
	}

	void StrikersPause::CloseKeys()
	{
		legend = {};
		binds = {};
		keys.reset();
	}

	void StrikersPause::Reset()
	{
		if (screen)
		{
			SaveSession();
		}

		keysAsked = closing = pausedHere = false;
		CloseKeys();
		settle = 0;
		list = {};
		screen.reset();
		pages.clear();
		hooks = {};
	}

} // namespace SuperStrikers
