#include "Scenes/StrikersResults.h"

#include "Engine/Runtime/Volumes.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "StrikersCommands.h"
#include "StrikersSession.h"
#include "Ui/StrikersBoards.h"
#include "Ui/StrikersLook.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace SuperStrikers
{

	int StrikersResults::Init()
	{
		Engine::ApplyVolume(*this);

		if (look.Enter(*this))
		{
			Showcase::Light(*this);
		}

		const Engine::GameGraphics::FrameScope graphics(*this, true);
		shownFor = 0;
		clickedPrompt = -1;
		leaving = false;
		input = {};
		showcase.Build(*this);
		music.Enter(*this, Place::Results);

		if (auto* render = GetRenderServices(); render && render->Ui)
		{
			page = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/Results.swimprefab");
			Kit::PlayUi(*this, "board_slam");
			Build();
		}

		Engine::ScreenSwipe::Prepare(*this);
		return 0;
	}

	void StrikersResults::Leave(const std::string& command)
	{
		if (!leaving)
		{
			leaving = true;
			SaveSession();
			Kit::PlayUi(*this, "swipe");
			Engine::ScreenSwipe::Go(*this, command);
		}
	}

	void StrikersResults::ToMenu(const char* page)
	{
		SetMenuPage(page);
		Leave("load StrikersMenu Super Strikers");
	}

	void StrikersResults::Build()
	{
		Session& session = CurrentSession();
		const std::array<int, 2> teams{ ClampTeam(session.ResultTeams[0]), ClampTeam(session.ResultTeams[1]) };
		const int winner = session.HasResult ? session.ResultWinner : -1;
		const int best = session.HasResult && session.ResultBest >= 0 && session.ResultBest < 2 * MaxPerTeam ? session.ResultBest : -1;
		const int star = best >= 0 ? teams[static_cast<std::size_t>(best / MaxPerTeam)] : winner >= 0 ? teams[static_cast<std::size_t>(winner)] : teams[0];
		const auto colours = Kit::MatchColours(teams[0], teams[1]);
		showcase.Show(*this, star, -1, best >= 0 ? best % MaxPerTeam : 1);
		showcase.Play(Action::Celebrate, best);

		Engine::UiView& view = page->GetView();
		artThere = Art::Ready();

		// Who won.
		const std::uint32_t colour = winner >= 0 ? colours[static_cast<std::size_t>(winner)] : Kit::Lime;
		const std::string title = !session.HasResult ? "NOTHING PLAYED YET" : winner < 0 ? "ALL SQUARE" : Kit::Upper(GetTeam(teams[static_cast<std::size_t>(winner)]).Name) + " WIN";

		for (const bool one : { false, true })
		{
			const std::string name = one ? "Long title" : "Title";
			view.SetVisible(name, one == (title.size() > 16));
			Paint(view, name, Art::Piece::Strip, colour);
			view.SetText(name + "/Text", title);
			view.SetTextColor(name + "/Text", Rgb(Kit::OnColour(colour)));
		}

		view.SetVisible("Match", session.HasResult);
		view.SetVisible("Numbers", session.HasResult);

		if (session.HasResult)
		{
			const float wide = view.GetDocument().GetStyle(view.Find("Score")).Width.Value;
			Boards::FillScore(view, teams, session.ResultScore, wide);
			view.SetVisible("Sudden death", session.ResultSuddenDeath);
			Boards::FillGoals(view, teams, session.ResultGoals, session.ResultSuddenDeath ? 4 : 5, true);
			Boards::FillStats(view, teams, session.ResultStats, wide, 8);
		}

		// The player of the match.
		view.SetVisible("Best", best >= 0);

		if (best >= 0)
		{
			const std::uint32_t own = Kit::TeamColour(star);
			Paint(view, "Best/Name", Art::Piece::Strip, own);
			view.SetText("Best/Name/Text", Kit::Upper(PlayerName(star, best % MaxPerTeam)));
			view.SetTextColor("Best/Name/Text", Rgb(Kit::OnColour(own)));
			int goals = 0;

			for (const GoalRecord& goal : session.ResultGoals)
			{
				goals += !goal.Own && goal.Player == best ? 1 : 0;
			}

			view.SetVisible("Goals scored", goals > 0);
			view.SetText("Goals scored/Text", goals == 1 ? "1 GOAL" : std::to_string(goals) + " GOALS");
		}

		// What next.
		std::vector<RowList::Row> rows;
		const auto add = [&](const char* label, std::function<void()> press)
		{
			RowList::Row row;
			row.Label = label;
			row.Press = std::move(press);
			rows.push_back(std::move(row));
		};

		if (session.Mode == PlayMode::Cup && session.Cup.Running())
		{
			add("ON WITH THE CUP", [this] { ToMenu("board"); });
		}
		else if (session.HasResult)
		{
			add(session.Mode == PlayMode::Watch ? "WATCH THEM AGAIN" : "REMATCH",
				[this, &session]
				{
					session.Seed = session.Seed * 1664525u + 1013904223u;
					Leave("load StrikersMatch Super Strikers");
				});
			add("CHANGE THE MATCH", [this] { ToMenu(CurrentSession().Mode == PlayMode::Watch ? "watch" : "setup"); });
		}

		add("MENU", [this] { ToMenu("main"); });
		list.Build(*page);
		list.Set(std::move(rows), 0);
		legend.OnClick = [this](Button what) { clickedPrompt = static_cast<int>(what); };
		legend.Build(*this, *page, "Prompts", 30.0f);
	}

	void StrikersResults::Update(double)
	{
		const Engine::GameGraphics::FrameScope graphics(*this, true);
		const float realDt = static_cast<float>(GetTime().RealDelta);
		Engine::ScreenSwipe::Update(*this, realDt);
		Art::Update(*this);

		if (++shownFor >= 3 && ((Art::Ready() && showcase.Ready(*this)) || shownFor > 90))
		{
			Engine::ScreenSwipe::Arrive(*this);
		}


		if (page)
		{
			page->Update(realDt);

			if (!artThere && Art::Ready())
			{
				Build(); // Its art was not there yet.
			}
		}

		music.Update(Place::Results, realDt);
		showcase.Update(*this, realDt, Showcase::Shot::Winner);

		if (!page || leaving)
		{
			return;
		}

		input.Poll(*this, realDt);
		legend.Set({ { Button::Confirm, "SELECT" }, { Button::Back, "MENU" } }, input.UsingGamepad());

		if (input.Pressed(Pad::Back) || std::exchange(clickedPrompt, -1) == static_cast<int>(Button::Back))
		{
			Kit::PlayUi(*this, "back");
			ToMenu(CurrentSession().Mode == PlayMode::Cup && CurrentSession().Cup.Running() ? "board" : "main");
			return;
		}

		const float wheel = GetInputSystem() ? GetInputSystem()->GetMouseScrollDelta() : 0.0f;

		switch (list.Update(input, wheel))
		{
		case RowList::Did::Moved:
			Kit::PlayUi(*this, "move");
			break;
		case RowList::Did::Pressed:
			Kit::PlayUi(*this, "select");
			break;
		default:
			break;
		}
	}

	int StrikersResults::Exit()
	{
		showcase.Destroy(*this);
		list = {};
		legend = {};
		page.reset();
		look.Leave(*this);
		return 0;
	}

} // namespace SuperStrikers
