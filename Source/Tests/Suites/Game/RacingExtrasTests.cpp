#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Game/Racing/Byways.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/GrandPrix.h"
#include "Game/Racing/RaceProgress.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/Smash.h"
#include "Game/Racing/Track.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

// The Grand Prix, what there is to find on each map and the things to drive through.
namespace
{

	using namespace Game::Racing;

	Session FinishedRace(const Session& before, const std::vector<int>& order)
	{
		Session session = before;
		session.Standings.clear();

		for (const int car : order)
		{
			PodiumEntry entry;
			entry.Name = "CAR " + std::to_string(car);
			entry.Car = car;
			entry.Player = car == 0;
			session.Standings.push_back(entry);
		}

		return session;
	}

	SWIM_TEST("Game.Racing", "GrandPrixScoresAndSetsTheNextGrid")
	{
		const int points[] = { 10, 7, 5, 3, 1, 0, 0 };

		for (int place = 1; place <= 7; ++place)
		{
			SWIM_CHECK_EQUAL(PointsFor(place), points[place - 1]);
		}

		SWIM_CHECK_EQUAL(PointsFor(0), 0);
		Session session;
		SWIM_CHECK_EQUAL(session.Cup.Races, 3);
		DefaultPicks(session.Cup);
		StartCup(session, 5u);
		SWIM_REQUIRE(session.Cup.Rounds.size() == 3);
		session = FinishedRace(session, { 3, 0, 1, 2, 4, 5 });
		ScoreRace(session);
		SWIM_CHECK(session.Cup.Grid == std::vector<int>({ 3, 0, 1, 2, 4, 5 })); // Second here starts second there.
		SWIM_CHECK_EQUAL(session.Cup.Drivers[0].Points, 7);
		NextRace(session);
		SWIM_CHECK_EQUAL(session.Track, session.Cup.Rounds[1].Track);
		session = FinishedRace(session, { 0, 3, 1, 2, 4, 5 });
		ScoreRace(session);
		SWIM_CHECK(!session.Cup.Last());
		// Level on 17 points and one win each: whoever won last leads.
		SWIM_CHECK_EQUAL(session.Cup.Drivers[0].Points, session.Cup.Drivers[3].Points);
		SWIM_CHECK_EQUAL(session.Cup.Table.front(), 0);
		NextRace(session);
		session = FinishedRace(session, { 1, 2, 3, 4, 5, 0 });
		ScoreRace(session);
		SWIM_CHECK(session.Cup.Last());
		SWIM_CHECK_EQUAL(session.Cup.Table.front(), 3);
		SWIM_CHECK_EQUAL(session.Cup.Drivers[0].Earned, 0);
	}

	SWIM_TEST("Game.Racing", "GrandPrixDrawsItsRounds")
	{
		Session session;
		session.Cup.Where = GrandPrix::Venue::OneMap;
		session.Cup.Picks[0].Track = 6;
		StartCup(session, 9u);
		std::set<int> routes;

		for (const GrandPrix::Round& round : session.Cup.Rounds)
		{
			SWIM_CHECK_EQUAL(round.Track, 6);
			routes.insert(round.Route);
		}

		SWIM_CHECK_EQUAL(routes.size(), std::size_t{ 3 }); // Three races, three ways round.
		session.Cup.Where = GrandPrix::Venue::Random;
		session.Cup.Races = 25;
		StartCup(session, 11u);
		SWIM_REQUIRE(session.Cup.Rounds.size() == 10);
		std::set<int> maps;

		for (const GrandPrix::Round& round : session.Cup.Rounds)
		{
			maps.insert(round.Track);
			SWIM_CHECK(round.Route >= 0 && round.Route < GetRouteCount(round.Track));
		}

		SWIM_CHECK_EQUAL(maps.size(), std::size_t{ 10 });
	}

	SWIM_TEST("Game.Racing", "EveryMapHasThingsToFind")
	{
		for (int map = 0; map < TrackCount; ++map)
		{
			const CourseDesign& design = GetCourse(map);
			const std::string name = design.Theme.Name ? design.Theme.Name : std::to_string(map);
			SWIM_CHECK_MESSAGE(design.Boards.size() >= 8 && design.Boards.size() < 32, name + ": billboards " + std::to_string(design.Boards.size()));
			SWIM_CHECK_MESSAGE(design.Targets.size() == 3, name + ": takedown spots");
			SWIM_CHECK_EQUAL(GetRouteCount(map), 3);
			std::set<int> boards;
			std::set<int> targets;
			bool stunt = false;

			for (int route = 0; route < GetRouteCount(map); ++route)
			{
				Track track;
				track.Generate(GetCourse(map + route * TrackCount));
				stunt = stunt || !track.GetStunts().empty();
				const CourseExtras extras = PlaceExtras(track);
				SWIM_CHECK_MESSAGE(extras.Faults.empty(), name + ": " + (extras.Faults.empty() ? "" : extras.Faults.front()));

				for (const LooseThing& thing : extras.Things)
				{
					if (thing.Board >= 0)
					{
						boards.insert(thing.Board);
					}

					// None floats, none is in the ground, and none is out of a car's reach.
					float nearest = 1e9f;
					float height = 0.0f;
					float half = 0.0f;

					for (int p = 0; p < track.GetPathCount(); ++p)
					{
						for (const TrackSample& s : track.GetPath(p).Samples)
						{
							const float d = std::hypot(s.Position.x - thing.At.x, s.Position.z - thing.At.z);

							if (d < nearest)
							{
								nearest = d;
								height = s.Position.y;
								half = s.HalfWidth;
							}
						}
					}

					SWIM_CHECK(nearest <= half + 1.5f && std::abs(height - thing.At.y) < 0.8f);
				}

				for (const TargetSpot& spot : extras.Targets)
				{
					targets.insert(spot.Id);
					SWIM_CHECK_MESSAGE(!spot.Name.empty(), name);
				}
			}

			// All of them can be found, whichever routes that takes.
			SWIM_CHECK_MESSAGE(boards.size() == design.Boards.size(), name + ": only " + std::to_string(boards.size()) + " billboards are on a road that is raced");
			SWIM_CHECK_MESSAGE(targets.size() == design.Targets.size(), name + ": only " + std::to_string(targets.size()) + " takedown spots are");
			SWIM_CHECK_MESSAGE(stunt, name + " has no big jump");
		}
	}

	SWIM_TEST("Game.Racing", "FindsAreKeptAndPayWithAPaint")
	{
		const std::string before = SaveProgress();
		LoadProgress("");
		SWIM_CHECK(!MapComplete(2));
		SWIM_CHECK(!PaintOwned(PaintCount + 2));
		SWIM_CHECK(PaintOwned(0));
		SWIM_CHECK(MarkFound(2, Find::Board, 1));
		SWIM_CHECK(!MarkFound(2, Find::Board, 1)); // Only once.
		SWIM_CHECK_EQUAL(CountFinds(2, Find::Board).Found, 1);

		for (int i = 0; i < static_cast<int>(GetCourse(2).Boards.size()); ++i)
		{
			(void)MarkFound(2, Find::Board, i);
		}

		for (int i = 0; i < static_cast<int>(GetCourse(2).Targets.size()); ++i)
		{
			(void)MarkFound(2, Find::Target, i);
		}

		SWIM_CHECK(!MapComplete(2));
		SWIM_CHECK(MarkFound(2, Find::Jump, 0));
		SWIM_CHECK(MapComplete(2) && PaintOwned(PaintCount + 2) && !PaintOwned(PaintCount + 3));
		const std::string saved = SaveProgress();
		LoadProgress("");
		SWIM_CHECK(!MapComplete(2));
		LoadProgress(saved);
		SWIM_CHECK(MapComplete(2));
		LoadProgress("rubbish/!!/9.x.");
		SWIM_CHECK(!MapComplete(2));
		SWIM_CHECK(!MarkFound(-1, Find::Board, 0) && !MarkFound(0, Find::Board, 32) && !PaintOwned(-1) && !PaintOwned(PaintCount + TrackCount));
		LoadProgress(before);
	}

	SWIM_TEST("Game.Racing", "ACarTouchesWhatItsBoxReaches")
	{
		LooseThing thing;
		thing.At = { 10.0f, 1.0f, 0.0f };
		thing.Half = { 2.0f, 0.4f };
		thing.Tall = 2.0f;
		const glm::vec3 half(1.0f, 0.6f, 2.2f);
		const glm::quat straight(1.0f, 0.0f, 0.0f, 0.0f);
		const glm::quat across = glm::angleAxis(1.5707963f, glm::vec3(0, 1, 0));
		SWIM_CHECK(Touches(thing, { 10.0f, 1.6f, 2.5f }, straight, half));
		SWIM_CHECK(!Touches(thing, { 10.0f, 1.6f, 2.8f }, straight, half));
		SWIM_CHECK(!Touches(thing, { 10.0f, 1.6f, 2.5f }, across, half)); // Its side is nearer than its nose.
		SWIM_CHECK(!Touches(thing, { 10.0f, 5.0f, 0.0f }, straight, half)); // Jumped over.
		SWIM_CHECK(!Touches(thing, { 13.2f, 1.6f, 0.0f }, straight, half));
		thing.Yaw = 1.5707963f;
		SWIM_CHECK(!Touches(thing, { 12.0f, 1.6f, 0.0f }, straight, half)); // Now it stands end on.
	}

	SWIM_TEST("Game.Racing", "EveryLooseThingHasABodyAndPieces")
	{
		for (int k = 0; k < static_cast<int>(LooseKind::Count); ++k)
		{
			SWIM_CHECK(BuildLoose(static_cast<LooseKind>(k)).TriangleCount() > 0);
			SWIM_CHECK(!PiecesOf(static_cast<LooseKind>(k)).empty());

			for (const int piece : PiecesOf(static_cast<LooseKind>(k)))
			{
				SWIM_CHECK(piece >= 0 && piece < LoosePieceCount && BuildLoosePiece(piece).TriangleCount() > 0);
			}
		}
	}

	SWIM_TEST("Render.Settings", "ResetEnvironmentForgetsThePlaceAndKeepsTheQuality")
	{
		Engine::RenderSettings settings;
		const Engine::RenderSettings fresh;
		settings.Rain = fresh.Rain;
		settings.EnvironmentIntensity = 7.0f;
		settings.MinimumLight = 0.4f;
		settings.Sharpening = 0.35f;
		settings.ResetEnvironment();
		SWIM_CHECK_EQUAL(settings.EnvironmentIntensity, fresh.EnvironmentIntensity);
		SWIM_CHECK_EQUAL(settings.MinimumLight, fresh.MinimumLight);
		SWIM_CHECK_EQUAL(settings.Sharpening, 0.35f); // The player's own choice.
	}

} // namespace
