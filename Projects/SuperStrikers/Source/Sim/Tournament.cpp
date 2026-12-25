#include "Sim/Tournament.h"

#include <algorithm>
#include <charconv>
#include <numeric>

namespace SuperStrikers
{

	namespace
	{

		void Shuffle(std::vector<int>& list, Rng& dice)
		{
			for (std::size_t i = list.size(); i > 1; --i)
			{
				std::swap(list[i - 1], list[static_cast<std::size_t>(dice.Below(static_cast<int>(i)))]);
			}
		}

		bool ByPoints(const TableRow& a, const TableRow& b)
		{
			const auto key = [](const TableRow& r) { return std::tuple(-r.Points, -(r.For - r.Against), -r.For, r.Team); };
			return key(a) < key(b);
		}

	} // namespace

	void Tournament::Start(CupFormat newFormat, int newPlayer, std::uint32_t newSeed)
	{
		*this = {};
		format = newFormat;
		player = newPlayer >= 0 && newPlayer < TeamCount ? newPlayer : -1;
		seed = newSeed;
		running = true;
		Rng dice(seed);
		std::vector<int> teams(TeamCount);
		std::iota(teams.begin(), teams.end(), 0);
		Shuffle(teams, dice);

		if (player >= 0)
		{
			std::iter_swap(teams.begin(), std::find(teams.begin(), teams.end(), player)); // In, whatever the size.
		}

		switch (format)
		{
		case CupFormat::Knockout4:
		case CupFormat::Knockout8:
			teams.resize(format == CupFormat::Knockout4 ? 4 : 8);
			Shuffle(teams, dice);
			rounds = format == CupFormat::Knockout4 ? 2 : 3;
			Pair(0, teams);
			break;
		case CupFormat::GroupsThenKnockout:
			Shuffle(teams, dice);
			rounds = 6; // Three of groups, quarters, semis, final.

			for (std::size_t g = 0; g < 4; ++g)
			{
				const std::vector<int> three(teams.begin() + static_cast<std::ptrdiff_t>(g * 3), teams.begin() + static_cast<std::ptrdiff_t>(g * 3 + 3));
				groups[g] = three;

				for (std::size_t r = 0; r < 3; ++r)
				{
					Fixture f;
					f.Home = three[r];
					f.Away = three[(r + 1) % 3];
					f.Round = static_cast<int>(r);
					f.Group = static_cast<int>(g);
					f.Stadium = static_cast<int>(GetTeam(f.Home).Home);
					f.Seed = dice.Next() | 1u;
					fixtures.push_back(f);
				}
			}

			break;
		case CupFormat::League:
		{
			Shuffle(teams, dice);
			rounds = TeamCount - 1;

			// The circle: one stands still, the others move round it.
			for (int r = 0; r < rounds; ++r)
			{
				for (int i = 0; i < TeamCount / 2; ++i)
				{
					Fixture f;
					f.Home = teams[static_cast<std::size_t>(i)];
					f.Away = teams[static_cast<std::size_t>(TeamCount - 1 - i)];

					if ((r + i) & 1)
					{
						std::swap(f.Home, f.Away);
					}

					f.Round = r;
					f.Stadium = static_cast<int>(GetTeam(f.Home).Home);
					f.Seed = dice.Next() | 1u;
					fixtures.push_back(f);
				}

				std::rotate(teams.begin() + 1, teams.end() - 1, teams.end());
			}

			break;
		}
		}
	}

	void Tournament::Pair(int roundIndex, const std::vector<int>& teams)
	{
		Rng dice(static_cast<std::uint64_t>(seed) * 977u + static_cast<std::uint64_t>(roundIndex));
		const bool final = teams.size() == 2;

		for (std::size_t i = 0; i + 1 < teams.size(); i += 2)
		{
			Fixture f;
			f.Home = teams[i];
			f.Away = teams[i + 1];
			f.Round = roundIndex;
			f.Stadium = static_cast<int>(final ? StadiumId::Colosseum : GetTeam(f.Home).Home);
			f.Seed = dice.Next() | 1u;
			fixtures.push_back(f);
		}
	}

	bool Tournament::PlayerIn() const
	{
		if (player < 0 || !running || finished)
		{
			return false;
		}

		if (format == CupFormat::League)
		{
			return true;
		}

		// A lost tie ends it; so does a group without them in the first two.
		for (const Fixture& f : fixtures)
		{
			if (IsKnockout(f) && f.Played && (f.Home == player || f.Away == player) && f.Winner != player)
			{
				return false;
			}
		}

		if (format == CupFormat::GroupsThenKnockout && round >= 3)
		{
			return std::any_of(fixtures.begin(), fixtures.end(), [&](const Fixture& f) { return f.Round >= 3 && (f.Home == player || f.Away == player); });
		}

		return true;
	}

	std::string Tournament::RoundName(int which) const
	{
		if (format == CupFormat::League)
		{
			return "MATCHDAY " + std::to_string(which + 1);
		}

		if (format == CupFormat::GroupsThenKnockout && which < 3)
		{
			return "GROUP STAGE - ROUND " + std::to_string(which + 1);
		}

		switch (rounds - which)
		{
		case 1:
			return "THE FINAL";
		case 2:
			return "SEMI-FINALS";
		case 3:
			return "QUARTER-FINALS";
		default:
			return "ROUND " + std::to_string(which + 1);
		}
	}

	std::vector<int> Tournament::Current() const
	{
		std::vector<int> list;

		for (std::size_t i = 0; i < fixtures.size() && running; ++i)
		{
			if (fixtures[i].Round == round)
			{
				list.push_back(static_cast<int>(i));
			}
		}

		return list;
	}

	int Tournament::PlayerFixture() const
	{
		for (const int i : Current())
		{
			if (const Fixture& f = fixtures[static_cast<std::size_t>(i)]; player >= 0 && (f.Home == player || f.Away == player))
			{
				return i;
			}
		}

		return -1;
	}

	void Tournament::Report(int fixture, const Match& match)
	{
		if (fixture < 0 || fixture >= static_cast<int>(fixtures.size()) || fixtures[static_cast<std::size_t>(fixture)].Played)
		{
			return;
		}

		const std::array<int, 2> score = match.Score();
		Report(fixture, score[0], score[1], match.Winner(), match.View().Half == 3);

		for (const GoalRecord& goal : match.Goals())
		{
			if (goal.Own || goal.Player < 0)
			{
				continue;
			}

			const int team = match.Setup().Teams[static_cast<std::size_t>(goal.Team)];
			const int slot = SlotOf(goal.Player);
			auto found = std::find_if(scorers.begin(), scorers.end(), [&](const Scorer& s) { return s.Team == team && s.Slot == slot; });

			if (found == scorers.end())
			{
				scorers.push_back({ team, slot, 0 });
				found = scorers.end() - 1;
			}

			++found->Goals;
		}
	}

	void Tournament::Report(int fixture, int homeGoals, int awayGoals, int winner, bool suddenDeath)
	{
		if (fixture < 0 || fixture >= static_cast<int>(fixtures.size()))
		{
			return;
		}

		Fixture& f = fixtures[static_cast<std::size_t>(fixture)];

		if (f.Played)
		{
			return;
		}

		f.HomeGoals = homeGoals;
		f.AwayGoals = awayGoals;
		f.SuddenDeath = suddenDeath;

		if (winner < 0 && IsKnockout(f))
		{
			winner = homeGoals >= awayGoals ? 0 : 1; // A cup tie has a winner.
		}

		f.Winner = winner < 0 ? -1 : (winner == 0 ? f.Home : f.Away);
		f.Played = true;
	}

	bool Tournament::RoundDone() const
	{
		if (!running)
		{
			return false;
		}

		return std::all_of(fixtures.begin(), fixtures.end(), [&](const Fixture& f) { return f.Round != round || f.Played; });
	}

	void Tournament::Advance()
	{
		if (!running || finished || !RoundDone())
		{
			return;
		}

		if (round + 1 >= rounds)
		{
			finished = true;
			champion = format == CupFormat::League ? Table().front().Team : fixtures.back().Winner;
			return;
		}

		if (format != CupFormat::League)
		{
			std::vector<int> through;

			if (format == CupFormat::GroupsThenKnockout && round == 2)
			{
				// Winners meet runners-up of the next group.
				std::array<std::vector<TableRow>, 4> tables;

				for (int g = 0; g < 4; ++g)
				{
					tables[static_cast<std::size_t>(g)] = Table(g);
				}

				through = { tables[0][0].Team, tables[1][1].Team, tables[2][0].Team, tables[3][1].Team, tables[1][0].Team, tables[0][1].Team, tables[3][0].Team, tables[2][1].Team };
			}
			else if (format != CupFormat::GroupsThenKnockout || round > 2)
			{
				for (const Fixture& f : fixtures)
				{
					if (f.Round == round)
					{
						through.push_back(f.Winner);
					}
				}
			}

			if (!through.empty())
			{
				Pair(round + 1, through);
			}
		}

		++round;
	}

	std::vector<TableRow> Tournament::Table(int group) const
	{
		std::vector<TableRow> rows;
		const auto row = [&](int team) -> TableRow&
		{
			for (TableRow& r : rows)
			{
				if (r.Team == team)
				{
					return r;
				}
			}

			rows.push_back({});
			rows.back().Team = team;
			return rows.back();
		};

		if (group >= 0 && group < 4)
		{
			for (const int team : groups[static_cast<std::size_t>(group)])
			{
				row(team);
			}
		}

		for (const Fixture& f : fixtures)
		{
			if (f.Group != group || (group < 0 && format != CupFormat::League))
			{
				continue;
			}

			row(f.Home);
			row(f.Away);

			if (!f.Played)
			{
				continue;
			}

			for (const bool home : { true, false })
			{
				TableRow& r = row(home ? f.Home : f.Away);
				++r.Played;
				r.For += home ? f.HomeGoals : f.AwayGoals;
				r.Against += home ? f.AwayGoals : f.HomeGoals;
				r.Won += f.Winner == r.Team ? 1 : 0;
				r.Drawn += f.Winner < 0 ? 1 : 0;
				r.Lost += f.Winner >= 0 && f.Winner != r.Team ? 1 : 0;
				r.Points = r.Won * 3 + r.Drawn;
			}
		}

		std::sort(rows.begin(), rows.end(), ByPoints);
		return rows;
	}

	std::vector<Scorer> Tournament::TopScorers(int most) const
	{
		std::vector<Scorer> list = scorers;
		std::sort(list.begin(), list.end(), [](const Scorer& a, const Scorer& b) { return std::tuple(-a.Goals, a.Team, a.Slot) < std::tuple(-b.Goals, b.Team, b.Slot); });

		if (static_cast<int>(list.size()) > most)
		{
			list.resize(static_cast<std::size_t>(std::max(0, most)));
		}

		return list;
	}

	std::string Tournament::Save() const
	{
		if (!running)
		{
			return {};
		}

		// Whole numbers, one after another; the first is the version.
		std::string text;
		const auto put = [&](auto value)
		{
			text += text.empty() ? "" : " ";
			text += std::to_string(static_cast<long long>(value));
		};

		put(1);
		put(format);
		put(player);
		put(seed);
		put(round);
		put(rounds);
		put(champion);
		put(finished);

		for (const std::vector<int>& group : groups)
		{
			put(group.size());

			for (const int team : group)
			{
				put(team);
			}
		}

		put(fixtures.size());

		for (const Fixture& f : fixtures)
		{
			put(f.Home);
			put(f.Away);
			put(f.Round);
			put(f.Group);
			put(f.HomeGoals);
			put(f.AwayGoals);
			put(f.Winner);
			put(f.Played);
			put(f.SuddenDeath);
			put(f.Stadium);
			put(f.Seed);
		}

		put(scorers.size());

		for (const Scorer& s : scorers)
		{
			put(s.Team);
			put(s.Slot);
			put(s.Goals);
		}

		return text;
	}

	bool Tournament::Load(std::string_view text)
	{
		bool good = true;
		const char* at = text.data();
		const char* const end = at + text.size();
		const auto get = [&](long long low, long long high) -> long long
		{
			while (at < end && *at == ' ')
			{
				++at;
			}

			long long value = 0;
			const auto [next, error] = std::from_chars(at, end, value);

			if (error != std::errc() || value < low || value > high)
			{
				good = false;
				return low;
			}

			at = next;
			return value;
		};
		const auto number = [&](long long low, long long high) { return static_cast<int>(get(low, high)); };

		if (get(1, 1) != 1 || !good)
		{
			return false;
		}

		Tournament next;
		next.format = static_cast<CupFormat>(number(0, 3));
		next.player = number(-1, TeamCount - 1);
		next.seed = static_cast<std::uint32_t>(get(0, 0xffffffffll));
		next.round = number(0, 64);
		next.rounds = number(1, 64);
		next.champion = number(-1, TeamCount - 1);
		next.finished = number(0, 1) != 0;

		for (std::vector<int>& group : next.groups)
		{
			const int count = number(0, TeamCount);

			for (int i = 0; i < count && good; ++i)
			{
				group.push_back(number(0, TeamCount - 1));
			}
		}

		const int count = number(1, 256);

		for (int i = 0; i < count && good; ++i)
		{
			Fixture f;
			f.Home = number(0, TeamCount - 1);
			f.Away = number(0, TeamCount - 1);
			f.Round = number(0, 64);
			f.Group = number(-1, 3);
			f.HomeGoals = number(0, 999);
			f.AwayGoals = number(0, 999);
			f.Winner = number(-1, TeamCount - 1);
			f.Played = number(0, 1) != 0;
			f.SuddenDeath = number(0, 1) != 0;
			f.Stadium = number(0, StadiumCount - 1);
			f.Seed = static_cast<std::uint32_t>(get(0, 0xffffffffll));
			next.fixtures.push_back(f);
		}

		const int names = number(0, 512);

		for (int i = 0; i < names && good; ++i)
		{
			Scorer s;
			s.Team = number(0, TeamCount - 1);
			s.Slot = number(0, MaxPerTeam - 1);
			s.Goals = number(0, 9999);
			next.scorers.push_back(s);
		}

		if (!good || next.round >= next.rounds)
		{
			return false;
		}

		next.running = true;
		*this = std::move(next);
		return true;
	}

} // namespace SuperStrikers
