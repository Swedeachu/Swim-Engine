#include "Game/Racing/GrandPrix.h"

#include "Game/Racing/CourseFile.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/Track.h"

#include <algorithm>
#include <numeric>
#include <random>

namespace Game::Racing
{

	int PointsFor(int place)
	{
		constexpr std::array<int, 5> points{ 10, 7, 5, 3, 1 };
		return place >= 1 && place <= static_cast<int>(points.size()) ? points[static_cast<std::size_t>(place - 1)] : 0;
	}

	const char* VenueName(GrandPrix::Venue venue)
	{
		switch (venue)
		{
		case GrandPrix::Venue::OneMap:
			return "ONE MAP, EVERY ROUTE";
		case GrandPrix::Venue::Several:
			return "PICK EACH RACE";
		case GrandPrix::Venue::Random:
			return "RANDOM";
		}

		return "";
	}

	void DefaultPicks(GrandPrix& cup)
	{
		for (int i = 0; i < GrandPrix::MostRaces; ++i)
		{
			cup.Picks[static_cast<std::size_t>(i)] = { i % TrackCount, 0 };
		}
	}

	void StartCup(Session& session, std::uint32_t seed)
	{
		GrandPrix& cup = session.Cup;
		cup.On = true;
		cup.Seed = seed;
		cup.Current = 0;
		cup.Races = std::clamp(cup.Races, 1, GrandPrix::MostRaces);
		cup.Drivers.clear();
		cup.Grid.clear();
		cup.Table.clear();
		cup.Rounds.clear();
		std::mt19937 random{ seed };
		std::vector<int> maps(static_cast<std::size_t>(TrackCount));
		std::iota(maps.begin(), maps.end(), 0);
		std::shuffle(maps.begin(), maps.end(), random); // Ten races, ten maps: none comes twice.

		for (int i = 0; i < cup.Races; ++i)
		{
			GrandPrix::Round round = cup.Picks[static_cast<std::size_t>(i)];

			if (cup.Where == GrandPrix::Venue::OneMap)
			{
				round.Track = std::clamp(cup.Picks[0].Track, 0, TrackCount - 1);
				round.Route = i % std::max(GetRouteCount(round.Track), 1);
			}
			else if (cup.Where == GrandPrix::Venue::Random)
			{
				round.Track = maps[static_cast<std::size_t>(i % TrackCount)];
				round.Route = static_cast<int>(random() % static_cast<unsigned>(std::max(GetRouteCount(round.Track), 1)));
			}

			cup.Rounds.push_back(round);
		}

		NextRace(session);
	}

	void NextRace(Session& session)
	{
		const GrandPrix& cup = session.Cup;

		if (cup.Last())
		{
			return;
		}

		const GrandPrix::Round& round = cup.Rounds[static_cast<std::size_t>(cup.Current)];
		session.Mode = GameMode::Race;
		session.Track = round.Track;
		session.Route = round.Route;
		session.Seed = (cup.Seed + static_cast<std::uint32_t>(cup.Current) * 7919u) | 1u;
	}

	void ScoreRace(Session& session)
	{
		GrandPrix& cup = session.Cup;

		if (cup.Last() || session.Standings.empty())
		{
			return;
		}

		cup.Drivers.resize(std::max(cup.Drivers.size(), session.Standings.size()));
		cup.Grid.clear();

		for (GrandPrix::Driver& driver : cup.Drivers)
		{
			driver.Earned = 0;
		}

		int place = 1;

		for (const PodiumEntry& entry : session.Standings)
		{
			if (entry.Car >= 0 && entry.Car < static_cast<int>(cup.Drivers.size()))
			{
				GrandPrix::Driver& driver = cup.Drivers[static_cast<std::size_t>(entry.Car)];
				driver.Name = entry.Name;
				driver.Earned = PointsFor(place);
				driver.Points += driver.Earned;
				driver.Wins += place == 1 ? 1 : 0;
				driver.Takedowns += entry.Takedowns;
				cup.Grid.push_back(entry.Car);
			}

			++place;
		}

		// Level on points: more wins, then whoever did better in the last race.
		cup.Table = cup.Grid;
		std::stable_sort(cup.Table.begin(), cup.Table.end(),
			[&](int a, int b)
			{
				const GrandPrix::Driver& one = cup.Drivers[static_cast<std::size_t>(a)];
				const GrandPrix::Driver& two = cup.Drivers[static_cast<std::size_t>(b)];
				return one.Points != two.Points ? one.Points > two.Points : one.Wins > two.Wins;
			});
		++cup.Current;
	}

	void CrownChampion(Session& session)
	{
		const GrandPrix& cup = session.Cup;
		std::vector<PodiumEntry> last = std::move(session.Standings);
		session.Standings.clear();

		for (const int car : cup.Table)
		{
			const auto found = std::find_if(last.begin(), last.end(), [car](const PodiumEntry& entry) { return entry.Car == car; });

			if (found == last.end())
			{
				continue;
			}

			PodiumEntry entry = *found;
			entry.Points = cup.Drivers[static_cast<std::size_t>(car)].Points;
			entry.Takedowns = cup.Drivers[static_cast<std::size_t>(car)].Takedowns;
			session.Standings.push_back(entry);

			if (entry.Player)
			{
				session.ResultPlace = static_cast<int>(session.Standings.size());
				session.ResultTakedowns = entry.Takedowns;
			}
		}

		session.ResultHeadline = session.ResultPlace == 1 ? "GRAND PRIX CHAMPION" : Ordinal(session.ResultPlace) + " IN THE GRAND PRIX";
	}

} // namespace Game::Racing
