#include "Game/Racing/CarModel.h"
#include "Game/Racing/ClipCheck.h"
#include "Game/Racing/CourseAudit.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/Track.h"
#include "Game/Racing/TrackScenery.h"
#include "Game/Racing/ZFightCheck.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

// Every Takedown Rush course keeps the course rules (docs/TakedownRushTracks.md): a file edited
// by hand that puts a corner under a jump, a house on air or a sign in the lanes fails here.
namespace
{

	using namespace Game::Racing;

	std::string Listed(const Track& track, const CourseReport& report)
	{
		std::string text = track.GetTheme().Name;

		for (const std::string& problem : report.Problems)
		{
			text += "\n    " + problem;
		}

		return text;
	}

	// Every route of every course, several at a time: a problem list each ("" when there is none).
	template <typename Check>
	std::array<std::string, CourseCount> EachCourse(const Check& check)
	{
		std::array<std::string, CourseCount> found;
		std::atomic<int> next{ 0 };

		for (int i = 0; i < CourseCount; ++i)
		{
			(void)GetCourse(i); // Read before the threads start.
		}

		std::vector<std::jthread> workers;

		for (unsigned k = 0; k < std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 8u); ++k)
		{
			workers.emplace_back([&]
			{
				for (int i = next++; i < CourseCount; i = next++)
				{
					Track track;
					track.Generate(GetCourse(i));
					const CourseReport report = check(track);
					found[static_cast<std::size_t>(i)] = report.Problems.empty() ? std::string() : Listed(track, report);
				}
			});
		}

		workers.clear(); // Joins them.
		return found;
	}

	SWIM_TEST("Game.Racing", "EveryCourseKeepsTheRoadRules")
	{
		for (const std::string& problems : EachCourse([](const Track& track) { return AuditCourse(track); }))
		{
			SWIM_CHECK_MESSAGE(problems.empty(), problems);
		}
	}

	SWIM_TEST("Game.Racing", "NothingFloatsClipsOrStandsInTheLanes")
	{
		const auto check = [](const Track& track)
		{
			TrackScenery land;
			land.Inspect(track);
			CourseReport report;
			AuditScenery(track, land, report);
			return report;
		};

		for (const std::string& problems : EachCourse(check))
		{
			SWIM_CHECK_MESSAGE(problems.empty(), problems);
		}
	}

	SWIM_TEST("Game.Racing", "NoCarHasTwoColoursInOnePlane")
	{
		for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
		{
			const auto fights = FindZFights(BuildCarBody(static_cast<BodyStyle>(i), true));
			SWIM_CHECK_MESSAGE(fights.empty(), "body style " + std::to_string(i) + ": " + std::to_string(fights.size()) + " places flicker");
		}

		// The check itself: a stripe in the plane of a panel is found, one 5 mm off it is not.
		for (const float lift : { 0.0f, 0.005f })
		{
			FlatMesh panel;
			const glm::vec3 up(0.0f, 1.0f, 0.0f);
			panel.Quad({ -1, 0, -1 }, { 1, 0, -1 }, { 1, 0, 1 }, { -1, 0, 1 }, SwPaint, &up);
			panel.Quad({ -0.2f, lift, -0.9f }, { 0.2f, lift, -0.9f }, { 0.2f, lift, 0.9f }, { -0.2f, lift, 0.9f }, SwStripe, &up);
			SWIM_CHECK_EQUAL(FindZFights(panel).empty(), lift > 0.0f);
			SeparateLayers(panel);
			SWIM_CHECK(FindZFights(panel).empty());
		}
	}

	SWIM_TEST("Game.Racing", "ClipCheckFindsWhatCutsIntoASign")
	{
		// A 10 x 5 m board five metres up, and a wall that passes behind, through or far from it.
		const std::vector<ClipShape> board{ { "board", { { -5, 5, 0 }, { 5, 5, 0 }, { 5, 10, 0 }, { -5, 5, 0 }, { 5, 10, 0 }, { -5, 10, 0 } } } };
		const auto wall = [](float x) { return std::vector<ClipShape>{ { "wall", { { x, 0, -4 }, { x, 0, 4 }, { x, 20, 0 } } } }; };
		const auto flat = [](float, float) { return 0.0f; };
		std::vector<std::string> faults;
		CheckClipping(board, wall(8.0f), flat, faults);
		SWIM_CHECK(faults.empty());
		CheckClipping(board, wall(2.0f), flat, faults);
		SWIM_CHECK(faults.size() == 1);
		faults.clear();
		CheckClipping(board, {}, [](float x, float) { return x > 3.0f ? 7.0f : 0.0f; }, faults);
		SWIM_CHECK(faults.size() == 1);
	}

} // namespace
