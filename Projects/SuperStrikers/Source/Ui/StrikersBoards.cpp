#include "Ui/StrikersBoards.h"

#include "Engine/Runtime/UiView.h"
#include "Ui/StrikersLook.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace SuperStrikers::Boards
{

	namespace
	{

		std::string Percent(int part, int all) { return all > 0 ? std::to_string(static_cast<int>(std::lround(100.0f * static_cast<float>(part) / static_cast<float>(all)))) + "%" : "-"; }

	} // namespace

	std::string Nickname(int team)
	{
		const std::string name = Kit::Upper(GetTeam(team).Name);

		if (IsEvil(team))
		{
			return name; // One word already, but for what they are.
		}

		const std::string last = name.substr(name.rfind(' ') + 1);
		// Half the league is called that.
		return last == "FC" || last == "UNITED" || last == "ROVERS" ? name.substr(0, name.find(' ')) : last;
	}

	std::string SideName(int team, Names names)
	{
		return names == Names::Last ? Nickname(team) : Kit::Upper(names == Names::Short ? GetTeam(team).Short : GetTeam(team).Name);
	}

	std::string GoalLine(const std::array<int, 2>& teams, const GoalRecord& goal)
	{
		// An own goal is one of the other side's.
		std::string line = Kit::Minute(goal.Minute) + "  ";
		line += goal.Player >= 0 ? PlayerName(teams[static_cast<std::size_t>(TeamOf(goal.Player))], SlotOf(goal.Player)) : std::string("OWN GOAL");


		if (goal.Own && goal.Player >= 0)
		{
			line += " OG";
		}

		if (goal.Worth > 1)
		{
			line += "  x" + std::to_string(goal.Worth);
		}

		return line;
	}

	void FillScore(Engine::UiView& view, const std::array<int, 2>& teams, const std::array<int, 2>& score, float width)
	{
		const auto colours = Kit::MatchColours(teams[0], teams[1]);
		// The name ends before the crest. Up to `Large` letters fit as large as can be, up to `Small`
		// a size smaller; where one of the two has more, both go by one word.
		const float room = width * 0.5f - 86.0f - 170.0f;
		const std::size_t large = static_cast<std::size_t>(room / (0.4f * 46.0f));
		const std::size_t small = static_cast<std::size_t>(room / (0.4f * 37.0f));
		const std::size_t longest = std::max(std::string_view(GetTeam(teams[0]).Name).size(), std::string_view(GetTeam(teams[1]).Name).size());

		for (const std::size_t i : { std::size_t{ 0 }, std::size_t{ 1 } })
		{
			const std::string side = i == 0 ? "Score/Home" : "Score/Away";
			const std::string name = longest <= small ? Kit::Upper(GetTeam(teams[i]).Name) : Nickname(teams[i]);
			const bool less = name.size() > large;
			Paint(view, side, Art::Piece::Slant, colours[i]);
			PaintCrest(view, side + " crest", teams[i]);

			for (const bool one : { false, true })
			{
				const std::string label = side + (one ? "/Long name" : "/Name");
				view.SetVisible(label, one == less);
				view.SetText(label, name);
				view.SetTextColor(label, Rgb(Kit::OnColour(colours[i])));
			}
		}

		view.SetText("Result/Text", score[0] < 0 ? std::string("VS") : std::to_string(score[0]) + " - " + std::to_string(score[1]));
	}

	void FillGoals(Engine::UiView& view, const std::array<int, 2>& teams, const std::vector<GoalRecord>& goals, std::size_t most, bool first)
	{
		view.SetVisible("Goals", !goals.empty());

		for (const int t : { 0, 1 })
		{
			std::vector<std::string> lines;

			for (const GoalRecord& goal : goals)
			{
				if (goal.Team == t)
				{
					lines.push_back(GoalLine(teams, goal));
				}
			}

			const bool many = lines.size() > most;

			if (many)
			{
				// The last line says how many there are beside those.
				const std::size_t keep = first ? most : most - 1;
				const std::size_t more = lines.size() - keep;
				lines.erase(first ? lines.begin() + static_cast<std::ptrdiff_t>(keep) : lines.begin(), first ? lines.end() : lines.end() - static_cast<std::ptrdiff_t>(keep));
				lines.push_back("AND " + std::to_string(more) + (first ? " MORE" : " BEFORE"));
			}

			const char* row = t == 0 ? "Home goals/Goal" : "Away goals/Goal";
			view.Repeat(row, lines.size());

			for (std::size_t i = 0; i < lines.size(); ++i)
			{
				view.GetRow(row, i).SetText("", lines[i]);

				if (many && i + 1 == lines.size())
				{
					view.GetRow(row, i).SetTextColor("", Rgb(first ? Kit::Chalk : Kit::Dust));
				}
			}
		}
	}

	void FillStats(Engine::UiView& view, const std::array<int, 2>& teams, const std::array<TeamStats, 2>& stats, float width, int most)
	{
		const auto colours = Kit::MatchColours(teams[0], teams[1]);
		const TeamStats& a = stats[0];
		const TeamStats& b = stats[1];
		const float ball = a.Possession + b.Possession;
		const auto whole = [](int v) { return std::to_string(v); };

		struct Line
		{
			const char* Label;
			std::string Left, Right;
			float A, B;
			bool Always;
		};

		std::vector<Line> lines = {
			{ "SHOTS (ON TARGET)", whole(a.Shots) + " (" + whole(a.OnTarget) + ")", whole(b.Shots) + " (" + whole(b.OnTarget) + ")", static_cast<float>(a.Shots), static_cast<float>(b.Shots), true },
			{ "POSSESSION", ball > 0.0f ? Kit::Number(100.0f * a.Possession / ball) + "%" : "-", ball > 0.0f ? Kit::Number(100.0f * b.Possession / ball) + "%" : "-", a.Possession, b.Possession, true },
			{ "EXPECTED GOALS", Kit::Number(a.ExpectedGoals, 2), Kit::Number(b.ExpectedGoals, 2), a.ExpectedGoals, b.ExpectedGoals, true },
			{ "PASSES COMPLETED", Percent(a.PassesDone, a.Passes), Percent(b.PassesDone, b.Passes), static_cast<float>(a.PassesDone), static_cast<float>(b.PassesDone), true },
			{ "SAVES", whole(a.Saves), whole(b.Saves), static_cast<float>(a.Saves), static_cast<float>(b.Saves), true },
			{ "TACKLES WON", whole(a.Tackles), whole(b.Tackles), static_cast<float>(a.Tackles), static_cast<float>(b.Tackles), true },
			{ "BIG HITS", whole(a.BigHits), whole(b.BigHits), static_cast<float>(a.BigHits), static_cast<float>(b.BigHits), false },
			{ "BEATEN BY SKILL", whole(a.Skills), whole(b.Skills), static_cast<float>(a.Skills), static_cast<float>(b.Skills), false },
			{ "SUPER STRIKES", whole(a.SuperStrikes), whole(b.SuperStrikes), static_cast<float>(a.SuperStrikes), static_cast<float>(b.SuperStrikes), false },
			{ "FOULS", whole(a.Fouls), whole(b.Fouls), static_cast<float>(a.Fouls), static_cast<float>(b.Fouls), false },
			{ "CARDS", whole(a.Yellows + a.Blues + a.Reds), whole(b.Yellows + b.Blues + b.Reds), static_cast<float>(a.Yellows + a.Blues + a.Reds), static_cast<float>(b.Yellows + b.Blues + b.Reds), false },
			{ "CORNERS", whole(a.Corners), whole(b.Corners), static_cast<float>(a.Corners), static_cast<float>(b.Corners), false },
		};

		std::erase_if(lines, [](const Line& line) { return !line.Always && line.A + line.B <= 0.0f; });
		lines.resize(std::min(lines.size(), static_cast<std::size_t>(most)));
		view.Repeat("Stat", lines.size());

		for (std::size_t i = 0; i < lines.size(); ++i)
		{
			const Line& line = lines[i];
			Engine::UiView& row = view.GetRow("Stat", i);
			row.SetText("Left", line.Left);
			row.SetText("Right", line.Right);
			row.SetText("Label", line.Label);
			// The two shares of one bar, from the middle out.
			const float all = line.A + line.B;
			const float share = all > 0.0f ? line.A / all : 0.5f;
			row.SetWidth("Home share", (width - 6.0f) * share);
			row.SetWidth("Away share", (width - 6.0f) * (1.0f - share));
			row.SetBackground("Home share", Rgb(colours[0], all > 0.0f ? 1.0f : 0.35f));
			row.SetBackground("Away share", Rgb(colours[1], all > 0.0f ? 1.0f : 0.35f));
		}
	}

	void FillTable(Engine::UiView& view, const std::string& in, const Tournament& cup, int group, const std::string& title, Names names)
	{
		const auto table = cup.Table(group);
		view.SetText(in + "Title", title);
		view.Repeat(in + "Side", table.size());

		for (std::size_t i = 0; i < table.size(); ++i)
		{
			const TableRow& entry = table[i];
			Engine::UiView& row = view.GetRow(in + "Side", i);
			const bool mine = entry.Team == cup.Player();
			const int difference = entry.For - entry.Against;
			row.SetBackground("", mine ? Rgb(Kit::Lime) : Rgb(Kit::Paper, i % 2 == 0 ? 0.09f : 0.04f));
			row.SetText("Place", std::to_string(i + 1));
			row.SetTextColor("Place", Rgb(mine ? Kit::Ink : Kit::Dust));
			PaintCrest(row, "Crest", entry.Team);

			for (const auto& [name, text] : { std::pair<const char*, std::string>{ "Name", SideName(entry.Team, names) }, { "Played", std::to_string(entry.Played) }, { "Won", std::to_string(entry.Won) },
					 { "Drawn", std::to_string(entry.Drawn) }, { "Lost", std::to_string(entry.Lost) }, { "Difference", (difference > 0 ? "+" : "") + std::to_string(difference) },
					 { "Points", std::to_string(entry.Points) } })
			{
				row.SetText(name, text);
				row.SetTextColor(name, Rgb(mine ? Kit::Ink : Kit::Paper));
			}
		}
	}

	void FillBracket(Engine::UiView& view, const std::string& name, const Tournament& cup, Names names)
	{
		// The rounds with ties in them, however the cup got there.
		std::vector<std::vector<const Fixture*>> rounds;

		for (int r = 0; r < cup.RoundCount(); ++r)
		{
			std::vector<const Fixture*> ties;

			for (const Fixture& fixture : cup.Fixtures())
			{
				if (fixture.Round == r && cup.IsKnockout(fixture))
				{
					ties.push_back(&fixture);
				}
			}

			if (!ties.empty())
			{
				rounds.push_back(std::move(ties));
			}
		}

		// Those to come are drawn as well: half as many each time, down to the final.
		constexpr const char* columns[] = { "First round", "Second round", "Final" };
		const std::size_t first = rounds.empty() ? (cup.Format() == CupFormat::Knockout4 ? 2u : 4u) : rounds.front().size();
		const std::size_t skipped = first >= 4 ? 0 : first == 2 ? 1 : 2; // The columns are for eight sides.

		for (std::size_t c = 0; c < std::size(columns); ++c)
		{
			const std::string column = name + "/" + columns[c];
			view.SetVisible(column, c >= skipped);

			if (c < skipped)
			{
				continue;
			}

			const std::string pattern = column + "/Tie";
			const std::size_t round = c - skipped;
			const std::size_t ties = std::max<std::size_t>(1, first >> round);
			view.Repeat(pattern, ties);

			for (std::size_t t = 0; t < ties; ++t)
			{
				Engine::UiView& tie = view.GetRow(pattern, t);
				const Fixture* fixture = round < rounds.size() && t < rounds[round].size() ? rounds[round][t] : nullptr;
				const bool goesOn = c + 1 < std::size(columns);
				tie.SetVisible("Now", fixture && !fixture->Played && fixture->Round == cup.Round());
				// On to the next round: out, along, and in.
				tie.SetVisible("Out", goesOn);
				tie.SetVisible("Down", goesOn && t % 2 == 0);
				tie.SetVisible("Up", goesOn && t % 2 == 1);
				tie.SetVisible("In", goesOn && t % 2 == 0);

				for (const int s : { 0, 1 })
				{
					const std::string side = s == 0 ? "Home" : "Away";
					const int team = fixture ? (s == 0 ? fixture->Home : fixture->Away) : -1;
					const bool won = fixture && fixture->Played && fixture->Winner == team && team >= 0;
					const bool lost = fixture && fixture->Played && !won;
					const bool own = team >= 0 && team == cup.Player() && !lost;
					const glm::vec4 ink = Rgb(own ? Kit::Ink : lost || team < 0 ? Kit::Dust : Kit::Paper);
					tie.SetBackground(side, own ? Rgb(Kit::Lime) : Rgb(Kit::Paper, won ? 0.2f : 0.09f));
					tie.SetVisible(side + "/Crest", team >= 0);

					if (team >= 0)
					{
						PaintCrest(tie, side + "/Crest", team);
					}

					tie.SetText(side + "/Name", team < 0 ? std::string("TO COME") : SideName(team, names));
					tie.SetTextColor(side + "/Name", ink);
					tie.SetVisible(side + "/Goals", fixture && fixture->Played);
					tie.SetText(side + "/Goals", fixture ? std::to_string(s == 0 ? fixture->HomeGoals : fixture->AwayGoals) : std::string());
					tie.SetTextColor(side + "/Goals", ink);
				}
			}
		}
	}

	void FillRatings(Engine::UiView& view, int team)
	{
		const TeamRating rating = RateTeam(team);
		const std::pair<const char*, int> bars[] = { { "ATTACK", rating.Attack }, { "DEFENCE", rating.Defence }, { "SPEED", rating.Speed }, { "FLAIR", rating.Flair } };
		view.Repeat("Rating", std::size(bars));

		for (std::size_t i = 0; i < std::size(bars); ++i)
		{
			Engine::UiView& row = view.GetRow("Rating", i);
			row.SetText("Name", bars[i].first);
			row.SetText("Number", std::to_string(bars[i].second));
			// 40 is as bad as they come and 100 as good: the bars show the difference.
			row.SetValue("Bar", std::clamp((static_cast<float>(bars[i].second) - 35.0f) / 65.0f, 0.05f, 1.0f));
			row.SetBackground("Bar/Fill", Rgb(Kit::TeamColour(team)));
			row.Play("Side");
		}
	}

} // namespace SuperStrikers::Boards
