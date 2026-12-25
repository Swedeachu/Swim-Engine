// TakedownRushTools: looks at the racing game's content from a command line, and is an MCP server
// (JSON-RPC over stdio) without arguments. The same tools are in the editor, as the plugin
// RacingTools; agents that have the editor open need only that.
//
//   claude mcp add takedown-rush -- "<this project>/.swim/Binaries/TakedownRushTools.exe"
//
//   audit [folder] [track...]                     every rule of CourseAudit.h, and maps
//   dress [track...]                              puts the houses, trees and landmarks into the scenes
//   cars                                          every number of the cars and paints
//   flicker                                       faces of two colours in one plane
//   extras <track>                                places for billboards and takedown spots
//   models <folder> <name>...                     pictures of the jumps' actors
//   shape <style 0-14> <seed> <file.flatmesh>     a wrecked car's mesh, for another game to load
//   swatches <r> <g> <b> <file.swatches>          the paint for it
//   convert <folder of course texts> <project> [again]   how the first scenes were made
#include "CourseJson.h"
#include "Dress.h"

#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/Tooling/Runtime/ToolTransports.h"
#include "Racing/CarFiles.h"
#include "Tools/Bake/Generators/CarModel.h"
#include "Racing/CourseAudit.h"
#include "Racing/CourseFile.h"
#include "Racing/CourseScene.h"
#include "Racing/RaceTypes.h"
#include "Tools/Bake/Generators/SceneryProps.h"
#include "Tools/Bake/Generators/SetPieceModels.h"
#include "Racing/Track.h"
#include "Racing/TrackMap.h"
#include "Tools/Bake/Generators/CourseMaker.h"
#include "Tools/Bake/Generators/ZFightCheck.h"
#include "Plugins/RacingTools/Source/RacingTools.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace TakedownRush;

namespace
{

	// "audit [folder] [track...]": every rule of CourseAudit.h, and a map of each course with its
	// corners marked (their places in corners.txt).
	int RunAudit(const std::vector<std::string>& args)
	{
		const std::filesystem::path folder = args.empty() ? std::filesystem::path() : std::filesystem::path(args[0]);
		std::vector<int> which;

		for (std::size_t i = 1; i < args.size(); ++i)
		{
			which.push_back(std::atoi(args[i].c_str()));
		}

		int wrong = 0;
		std::string places;
		std::unique_ptr<CoursePlace> place;
		int placed = -1;

		for (int i = 0; i < CourseCount; ++i)
		{
			if (!which.empty() && std::find(which.begin(), which.end(), i) == which.end())
			{
				continue;
			}

			const Track& track = RacingTools::GetTrack(i);
			CourseReport report = AuditCourse(track);
			{
				if (!place || i % TrackCount != placed)
				{
					placed = i % TrackCount;
					place = std::make_unique<CoursePlace>(placed);
				}

				CourseMaker maker;
				maker.Inspect(track, place->Shared);
				AuditScenery(track, maker.GetLand(), maker.GetFaults(), report);
			}
			std::printf("%d %-22s lap %.0f m, straight %.0f, tightest %.0f, grade %.1f %%, landing %.0f, shortcuts save", i, track.GetTheme().Name, report.Length,
				report.LongestStraight, report.TightestRadius, report.SteepestGrade, report.ShortestLanding);

			for (const float saving : report.ShortcutSaving)
			{
				std::printf(" %.0f", saving);
			}

			std::printf("\n");

			// Where the jumps are: what a course file needs to put a gorge or a railway under one.
			for (const CourseJump& jump : track.GetDesign().Jumps)
			{
				const float at = track.AlongCorner(jump.At);
				const TrackFrame lip = track.Sample(0, at);
				std::printf("  jump %.2f at %.0f m: (%.0f, %.0f) height %.1f, heading (%.2f, %.2f), %s\n", jump.At, at, lip.Position.x, lip.Position.z, lip.Position.y,
					lip.Forward.x, lip.Forward.z, jump.Gap > 0.0f ? jump.Piece.c_str() : "no gap");
			}

			for (const std::string& problem : report.Problems)
			{
				std::printf("    %s\n", problem.c_str());
				++wrong;
			}

			if (!folder.empty())
			{
				constexpr int MapSize = 900;
				Swim::Tooling::WritePng(folder / ("map" + std::to_string(i) + ".png"), RacingTools::DrawMap(track, MapSize, true));
				const TrackMapTransform to = MakeTrackMapTransform(track, MapSize);

				for (std::size_t k = 0; k < track.GetDesign().Corners.size(); ++k)
				{
					const glm::vec2 at = to.ToPixel({ track.GetDesign().Corners[k].At.x, 0.0f, track.GetDesign().Corners[k].At.y });
					places += std::to_string(i) + " " + std::to_string(k) + " " + std::to_string(at.x) + " " + std::to_string(at.y) + "\n";
				}
			}
		}

		if (!folder.empty())
		{
			std::ofstream(folder / "corners.txt") << places;
		}

		return wrong ? 1 : 0;
	}

	// "dress [track...]": Dress.h, for the courses named or all of them.
	int RunDress(const std::vector<std::string>& args, const std::filesystem::path& project)
	{
		int wrong = 0;

		for (int i = 0; i < TrackCount; ++i)
		{
			if (!args.empty() && std::find(args.begin(), args.end(), std::to_string(i)) == args.end())
			{
				continue;
			}

			std::string done;
			const std::string problem = DressScene(project / GetCourse(i).File, i, done);
			std::printf("%d %s: %s\n", i, GetCourse(i).Name.c_str(), problem.empty() ? done.c_str() : problem.c_str());
			wrong += problem.empty() ? 0 : 1;
		}

		return wrong;
	}

	// "convert <folder with course texts> <project folder>": the courses as scenes and the cars and
	// paints as asset files of a project. It can be run again; it writes over what is there.
	int RunConvert(const std::filesystem::path& from, const std::filesystem::path& project, bool again)
	{
		int wrong = 0;
		int made = 0;
		int kept = 0;
		std::error_code code;
		std::filesystem::create_directories(project / "Scenes", code);

		for (const auto& entry : std::filesystem::directory_iterator(from))
		{
			if (entry.path().extension() != ".json")
			{
				continue;
			}

			try
			{
				const auto document = WriteCourse(*ReadCourseText(entry.path()));
				auto file = project / "Scenes" / entry.path().filename();
				file.replace_extension(".swimscene");
				std::string error;

				if (!again && std::filesystem::exists(file, code))
				{
					++kept; // Somebody may have changed it in the editor since.
					continue;
				}

				if (!Engine::SaveSceneFile(file, document, &error) || !ReadCourse(document, error))
				{
					throw std::runtime_error(error);
				}

				++made;
			}
			catch (const std::exception& error)
			{
				std::printf("%s: %s\n", entry.path().filename().string().c_str(), error.what());
				++wrong;
			}
		}

		// Where the project starts: the game's own menu.
		Engine::SceneDocument menu;
		menu.Name = "Menu";
		Engine::ComponentRecord start;
		start.Type = "Game Scene";
		Engine::SetField(start.Fields, "Scene", Engine::Value::MakeString("RacingMenu"));
		menu.Settings.Components.push_back(std::move(start));
		const auto menuFile = project / "Scenes" / "Menu.swimscene";
		wrong += (!again && std::filesystem::exists(menuFile, code)) || Engine::SaveSceneFile(menuFile, menu) ? 0 : 1;
		std::printf("%d courses written, %d there already and kept (add \"again\" to replace them), %d failed\n", made, kept, wrong);
		return wrong ? 1 : 0;
	}

	// "cars": all numbers of the cars and paints, exactly.
	int RunCars()
	{
		for (int i = 0; i < CarTypeCount; ++i)
		{
			const CarType& c = GetCarType(i);
			const CarTuning t = MakeTuning(c.Stats, c.Style, i);
			std::printf("%d %s|%s|%d|%a %a %a %a %a|%a\n", i, c.Name, c.Tagline, static_cast<int>(c.Style), c.Stats.Speed, c.Stats.Acceleration, c.Stats.Handling, c.Stats.Strength,
				c.Stats.Boost, c.EnginePitch);
			std::printf("   %a %a %a %a %a %a %a %a %a %a %a|%a %a %a %a %a\n", t.TopSpeed, t.BoostSpeed, t.Accel, t.BoostAccel, t.Grip, t.TurnRate, t.Mass, t.TakedownPower, t.BoostCapacity,
				t.BoostFill, t.BoostDrain, t.HalfExtents.x, t.HalfExtents.y, t.HalfExtents.z, t.WheelRadius, t.RideHeight);
		}

		for (int i = 0; i < PaintCount + WonPaintCount; ++i)
		{
			CarLook look;
			look.Paint = i;
			const glm::vec3 p = GetPaint(i);
			std::printf("%d %s|%a %a %a|%d %d\n", i, PaintName(i), p.x, p.y, p.z, static_cast<int>(FinishOf(look)), static_cast<int>(RimsOf(look)));
		}

		return 0;
	}

	// Every car, whole and wrecked: faces of two colours in one plane (they flicker).
	int RunFlicker()
	{
		static const char* const Names[] = { "hatch", "coupe", "muscle", "super", "hot rod", "monster", "pickup", "rally", "grand tourer", "interceptor", "sedan", "van", "bus", "truck", "taxi" };
		int wrong = 0;

		for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
		{
			const auto style = static_cast<BodyStyle>(i);
			const FlatMesh body = BuildCarBody(style, true);
			const auto fights = FindZFights(body);
			std::printf("%-13s %6zu triangles, %zu places\n", Names[i], body.TriangleCount(), fights.size());

			for (const ZFight& f : fights)
			{
				std::printf("    colours %d and %d over %.1f cm2, %.2f mm apart, at %.2f %.2f %.2f\n", f.SwatchA, f.SwatchB, f.Area * 10000.0f, f.Gap * 1000.0f, f.At.x, f.At.y, f.At.z);
				++wrong;
			}
		}

		return wrong ? 1 : 0;
	}

} // namespace

int main(int argc, char** argv)
{
	const std::filesystem::path project = std::filesystem::path(SWIM_PROJECT_FOLDER);
	RacingTools::RefreshFiles(project);

	if (argc > 1 && std::string(argv[1]) == "audit")
	{
		return RunAudit(std::vector<std::string>(argv + 2, argv + argc));
	}

	if (argc > 1 && std::string(argv[1]) == "dress")
	{
		return RunDress(std::vector<std::string>(argv + 2, argv + argc), project);
	}

	if (argc > 3 && std::string(argv[1]) == "convert")
	{
		return RunConvert(argv[2], argv[3], argc > 4 && std::string(argv[4]) == "again");
	}

	if (argc > 1 && std::string(argv[1]) == "cars")
	{
		return RunCars();
	}

	// Lines for a course file: places for its billboards and takedown spots.
	if (argc > 2 && std::string(argv[1]) == "extras")
	{
		Track track;
		track.Generate(GetCourse(std::atoi(argv[2])));
		std::printf("%s", SuggestExtras(track).c_str());
		return 0;
	}

	// models <folder> <name>...: pictures of the jumps' actors.
	if (argc > 3 && std::string(argv[1]) == "models")
	{
		const PaletteImages palette = MakeEnvPalette(GetTrackTheme(0));

		for (int k = 3; k < argc; ++k)
		{
			const FlatMesh mesh = SetPieceModel(argv[k]);
			std::printf("%s: %zu triangles\n", argv[k], mesh.TriangleCount());
			Swim::Tooling::WritePng(std::filesystem::path(argv[2]) / (std::string(argv[k]) + ".png"), RacingTools::DrawMesh(mesh, palette, 760));
		}

		return 0;
	}

	if (argc > 4 && std::string(argv[1]) == "shape")
	{
		const auto style = static_cast<BodyStyle>(std::clamp(std::atoi(argv[2]), 0, static_cast<int>(BodyStyle::Count) - 1));
		return CrumpleBody(BuildCarBody(style, true), style, static_cast<std::uint32_t>(std::atoi(argv[3]))).Save(argv[4]) ? 0 : 1;
	}

	if (argc > 5 && std::string(argv[1]) == "swatches")
	{
		const glm::vec3 paint(std::strtof(argv[2], nullptr), std::strtof(argv[3], nullptr), std::strtof(argv[4], nullptr));
		return SaveSwatches(argv[5], MakeCarSwatches(paint, paint * 0.6f, false)) ? 0 : 1;
	}

	if (argc > 1 && std::string(argv[1]) == "flicker")
	{
		return RunFlicker();
	}

	Swim::Tooling::ToolServerInfo info;
	info.Name = "takedown-rush-tools";
	info.Instructions = "Inspect Takedown Rush's procedural tracks, cars and meshes. Start with racing_list, then racing_track or racing_car.";
	Swim::Tooling::ToolServer server(info);

	for (Swim::Tooling::ToolDesc& tool : RacingTools::MakeTools(project))
	{
		Swim::Tooling::ToolDesc served = tool;
		served.Handler = [project, tool = std::move(tool)](const Swim::Tooling::Json& arguments)
		{
			RacingTools::RefreshFiles(project); // Somebody may be editing them.
			return RacingTools::Run(tool, arguments).Result;
		};
		server.Register(std::move(served));
	}

	Swim::Tooling::StdioToolTransport transport;
	transport.Start(server);

	while (transport.IsRunning())
	{
		if (server.Pump() == 0)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
	}

	return 0;
}
