#include "Tools/Bake/Generators/CarModel.h"
#include "Tools/Bake/Generators/ClipCheck.h"
#include "Racing/CourseAudit.h"
#include "Racing/CourseFile.h"
#include "Racing/RacingContent.h"
#include "Racing/Track.h"
#include "Tools/Bake/Generators/CourseMaker.h"
#include "Tools/Bake/Generators/LooseCheck.h"
#include "Tools/Bake/Generators/ZFightCheck.h"
#include "Tests/Framework/Test.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Every Takedown Rush course keeps the course rules (Docs/TakedownRushTracks.md): a file edited
// by hand that puts a corner under a jump, a house on air or a sign in the lanes fails here.
namespace
{

	using namespace TakedownRush;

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
					const CourseReport report = check(track, i);
					found[static_cast<std::size_t>(i)] = report.Problems.empty() ? std::string() : Listed(track, report);
				}
			});
		}

		workers.clear(); // Joins them.
		return found;
	}

	SWIM_TEST("TakedownRush", "EveryCourseKeepsTheRoadRules")
	{
		for (const std::string& problems : EachCourse([](const Track& track, int) { return AuditCourse(track); }))
		{
			SWIM_CHECK_MESSAGE(problems.empty(), problems);
		}
	}

	// The land is made once for all ways round, from the first one's roads: where another way is a
	// shut road there, it has to run as high as when it is raced.
	SWIM_TEST("TakedownRush", "AShutRoadHasTheHillsItIsRacedOn")
	{
		for (int place = 0; place < TrackCount; ++place)
		{
			Track first;
			first.Generate(GetCourse(place));

			for (int route = 1; route < GetRouteCount(place); ++route)
			{
				Track raced;
				raced.Generate(GetCourse(place + route * TrackCount));
				float worst = 0.0f;

				for (int path = 1; path < first.GetRoadCount(); ++path)
				{
					if (!first.GetPath(path).Shut)
					{
						continue;
					}

					for (const TrackSample& shut : first.GetPath(path).Samples)
					{
						const auto flat = [&](const TrackSample& s) { return glm::length(glm::vec2(s.Position.x - shut.Position.x, s.Position.z - shut.Position.z)); };
						const auto& main = raced.GetPath(0).Samples;
						const auto near = std::min_element(main.begin(), main.end(), [&](const TrackSample& a, const TrackSample& b) { return flat(a) < flat(b); });

						if (flat(*near) < 3.0f)
						{
							worst = std::max(worst, std::abs(near->Position.y - shut.Position.y));
						}
					}
				}

				SWIM_CHECK_MESSAGE(worst < 4.5f, std::string(first.GetTheme().Name) + ", route " + std::to_string(route + 1) + ": " + std::to_string(worst) + " m apart");
			}
		}
	}

	SWIM_TEST("TakedownRush", "NothingFloatsClipsOrStandsInTheLanes")
	{
		// Each place once, for all its ways round.
		std::array<std::unique_ptr<CoursePlace>, TrackCount> places;
		std::array<std::once_flag, TrackCount> made;
		const auto check = [&](const Track& track, int course)
		{
			const auto at = static_cast<std::size_t>(course % TrackCount);
			std::call_once(made[at], [&] { places[at] = std::make_unique<CoursePlace>(static_cast<int>(at)); });
			CourseMaker maker;
			maker.Inspect(track, places[at]->Shared);
			CourseReport report;
			AuditScenery(track, maker.GetLand(), maker.GetFaults(), report);
			return report;
		};

		for (const std::string& problems : EachCourse(check))
		{
			SWIM_CHECK_MESSAGE(problems.empty(), problems);
		}
	}

	SWIM_TEST("TakedownRush", "NoCarHasTwoColoursInOnePlane")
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

	std::string Listed(const std::vector<LoosePart>& parts)
	{
		std::string text;

		for (const LoosePart& part : parts)
		{
			const auto put = [](const glm::vec3& p) { return std::format("{:.2f} {:.2f} {:.2f}", p.x, p.y, p.z); };
			text += "\n    colour " + std::to_string(part.Tag) + " from " + put(part.Min) + " to " + put(part.Max);
		}

		return text;
	}

	SWIM_TEST("TakedownRush", "NoCarHasAPartInTheAir")
	{
		ForEachTask(static_cast<int>(BodyStyle::Count), [](int i) { (void)BuildCarBody(static_cast<BodyStyle>(i)); });

		for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
		{
			LooseShape shape;
			shape.Add(BuildCarBody(static_cast<BodyStyle>(i)));
			const auto loose = FindLooseParts(shape);
			SWIM_CHECK_MESSAGE(loose.empty(), std::string(GetStyleFile(static_cast<BodyStyle>(i))) + Listed(loose));
		}
	}

	SWIM_TEST("TakedownRush", "NothingBuiltHasAPartInTheAir")
	{
		std::array<std::string, TrackCount> found;
		ForEachTask(TrackCount,
			[&](int place)
			{
				Track track;
				track.Generate(GetCourse(place));
				CourseMaker maker;
				maker.Make(track, CourseMaker::Part::Place);
				std::map<std::string, LooseShape> models;
				const auto add = [&](const std::string& model, const std::vector<CourseMaker::Shape>& shapes)
				{
					for (const CourseMaker::Shape& shape : shapes)
					{
						shape.Uv.Empty() ? models[model].Add(shape.Flat) : models[model].Add(shape.Uv, 1000 + static_cast<int>(shape.Material));
					}
				};

				for (const CourseMaker::Shape& shape : maker.GetShapes())
				{
					if (shape.Model.starts_with("Landmarks/"))
					{
						add(shape.Model, { shape });
					}
				}

				for (const PropModel& prop : GetPropModels(track.GetTheme()))
				{
					add("Props/" + prop.Name, MakeProp(prop));
				}

				for (const auto& [model, shape] : models)
				{
					if (model.find(" Wall ") != std::string::npos)
					{
						continue; // The barrier holds it.
					}

					// A landmark stands on the land as it is there, a prop on the level.
					glm::vec3 at(0.0f);
					float yaw = 0.0f;
					const bool placed = !model.starts_with("Props/");

					for (const CourseMaker::Stood& stood : maker.GetStood())
					{
						if (stood.Model == model)
						{
							at = stood.At;
							yaw = stood.Yaw;
						}
					}

					const glm::quat turn = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
					const auto loose = FindLooseParts(shape, 0.06f,
						[&](const glm::vec3& p)
						{
							const glm::vec3 there = placed ? at + turn * p : p;
							return there.y <= 0.1f + (placed ? maker.GroundHeight(there.x, there.z) : 0.0f);
						});

					if (!loose.empty())
					{
						found[static_cast<std::size_t>(place)] += "\n  " + std::string(track.GetTheme().Name) + " " + model + Listed(loose);
					}
				}
			});

		for (const std::string& loose : found)
		{
			SWIM_CHECK_MESSAGE(loose.empty(), loose);
		}
	}

	SWIM_TEST("TakedownRush", "ClipCheckFindsWhatCutsIntoASign")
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
