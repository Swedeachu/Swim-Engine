#include "Racing/CourseFile.h"
#include "Racing/CourseScene.h"
#include "Racing/RaceFiles.h"

#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace TakedownRush
{

	namespace
	{

		// The race turned off onto shut road `index`: its points take the place of the corners it
		// passes by, those become the shut road, and every place written as a corner number moves
		// along with them.
		void Divert(CourseDesign& c, std::size_t index)
		{
			if (index >= c.Roads.size() || c.Roads[index].To <= c.Roads[index].From)
			{
				throw std::runtime_error("a route needs a road with \"from\" before \"to\"");
			}

			const CourseRoad road = c.Roads[index];
			const int count = static_cast<int>(c.Corners.size());
			const auto corner = [&](float number)
			{
				const int a = static_cast<int>(std::floor(number));
				const CourseCorner& p = c.Corners[static_cast<std::size_t>(a % count)];
				const CourseCorner& q = c.Corners[static_cast<std::size_t>((a + 1) % count)];
				const float t = number - std::floor(number);
				return CourseCorner{ glm::mix(p.At, q.At, t), glm::mix(p.Height, q.Height, t), road.Radius, t < 0.5f ? p.Width : q.Width, 0.0f };
			};
			const float fromFloor = std::floor(road.From);
			const float toCeil = std::ceil(road.To);
			std::vector<CourseCorner> corners(c.Corners.begin(), c.Corners.begin() + static_cast<int>(fromFloor) + 1);
			const float in = static_cast<float>(corners.size()); // The number of the point it turns off at.
			corners.push_back(corner(road.From));

			for (std::size_t k = 0; k < road.Via.size(); ++k)
			{
				const float t = static_cast<float>(k + 1) / static_cast<float>(road.Via.size() + 1);
				corners.push_back({ road.Via[k], glm::mix(corner(road.From).Height, corner(road.To).Height, t), road.Radius });
			}

			const float out = static_cast<float>(corners.size());
			corners.push_back(corner(road.To));
			const float after = static_cast<float>(corners.size());

			for (int k = static_cast<int>(toCeil); k < count; ++k)
			{
				corners.push_back(c.Corners[static_cast<std::size_t>(k)]);
			}

			// Where an old number is now; below 0 on the stretch that is shut.
			const auto moved = [&](float number)
			{
				if (number <= road.From)
				{
					return number <= fromFloor ? number : fromFloor + (number - fromFloor) / std::max(road.From - fromFloor, 1e-3f);
				}

				if (number < road.To)
				{
					return -1.0f;
				}

				return number >= toCeil ? number - toCeil + after : out + (number - road.To) / std::max(toCeil - road.To, 1e-3f);
			};
			const auto keep = [&](auto& list, auto&& ends)
			{
				std::erase_if(list, [&](auto& item)
					{
						bool gone = false;

						for (float* number : ends(item))
						{
							*number = moved(*number);
							gone = gone || *number < 0.0f;
						}

						return gone;
					});
			};
			CourseRoad shut;
			shut.From = in;
			shut.To = out;
			shut.Radius = 70.0f;

			for (int k = static_cast<int>(fromFloor) + 1; k < static_cast<int>(toCeil); ++k)
			{
				shut.Via.push_back(c.Corners[static_cast<std::size_t>(k)].At);
				shut.Heights.push_back(c.Corners[static_cast<std::size_t>(k)].Height);
			}

			c.Roads.erase(c.Roads.begin() + static_cast<std::ptrdiff_t>(index));
			keep(c.Jumps, [](CourseJump& j) { return std::vector<float*>{ &j.At }; });
			keep(c.Tunnels, [](CourseTunnel& t) { return std::vector<float*>{ &t.From, &t.To }; });
			std::erase_if(c.Shortcuts, [&](const CourseShortcut& cut) { return cut.From < road.To + 0.3f && cut.To > road.From - 0.3f; });
			keep(c.Shortcuts, [](CourseShortcut& cut) { return std::vector<float*>{ &cut.From, &cut.To }; });
			keep(c.Roads, [](CourseRoad& r) { return r.To >= 0.0f ? std::vector<float*>{ &r.From, &r.To } : std::vector<float*>{ &r.From }; });
			keep(c.Zones, [](CourseZone& z) { return std::vector<float*>{ &z.From, &z.To }; });

			for (CourseJump jump : road.Jumps)
			{
				jump.At = glm::mix(in, out, jump.At);
				c.Jumps.push_back(jump);
			}

			c.Start = std::max(moved(c.Start), 0.0f);
			c.Corners = std::move(corners);
			c.Roads.push_back(std::move(shut));
			c.Photo = 0.0f;
		}

		std::unique_ptr<CourseDesign> MakeRoute(const CourseDesign& course, const CourseRoute& route)
		{
			auto out = std::make_unique<CourseDesign>(course);
			out->RouteName = route.Name;
			std::vector<int> roads = route.Roads;
			// From the last one back: the numbers of the ones before stay what they are.
			std::sort(roads.begin(), roads.end(), [&](int a, int b)
				{ return course.Roads.at(static_cast<std::size_t>(a)).From > course.Roads.at(static_cast<std::size_t>(b)).From; });

			for (const int road : roads)
			{
				const CourseRoad& wanted = course.Roads.at(static_cast<std::size_t>(road));
				const auto found = std::find_if(out->Roads.begin(), out->Roads.end(), [&](const CourseRoad& r) { return r.Via == wanted.Via; });

				if (found == out->Roads.end())
				{
					throw std::runtime_error("the roads of route \"" + route.Name + "\" cross each other");
				}

				Divert(*out, static_cast<std::size_t>(found - out->Roads.begin()));
			}

			FinishCourse(*out);
			return out;
		}

		// A course to stand on when its file is missing.
		std::unique_ptr<CourseDesign> Oval()
		{
			auto out = std::make_unique<CourseDesign>();
			out->Name = "Missing Course";
			out->Corners = { { { -400, -200 }, 0, 150 }, { { 400, -200 }, 0, 150 }, { { 400, 200 }, 0, 150 }, { { -400, 200 }, 0, 150 } };
			TrackTheme& theme = out->Theme;
			theme.Kind = Scenery::Freeway;
			theme.LanesPerSide = 2;
			theme.LaneWidth = 4.2f;
			theme.SkyZenith = { 0.1f, 0.3f, 0.8f };
			theme.SkyHorizon = { 0.6f, 0.7f, 0.9f };
			theme.SunColor = { 10, 9, 8 };
			theme.SunElevation = 40.0f;
			theme.Fog = { 0.6f, 0.7f, 0.8f };
			theme.FogDensity = 0.001f;
			theme.Ground = theme.Wall = theme.Accent = glm::vec3(0.5f);
			theme.Saturation = 1.0f;
			theme.Name = out->Name.c_str();
			theme.Region = out->Region.c_str();
			return out;
		}

		struct Shelf
		{
			std::unique_ptr<CourseDesign> Course;
			std::vector<std::unique_ptr<CourseDesign>> Routes; // From route 1 on.
			std::shared_ptr<const Engine::SceneDocument> Scene;
		};

		struct Library
		{
			std::mutex Lock;
			std::array<Shelf, TrackCount> Shelves;
			std::vector<Shelf> Old; // Something may still point at them.
			std::uint64_t Version = 0; // Of the files they were read from (GetRaceFilesVersion); 0 none.
			std::atomic<std::uint64_t> Changes = 0;
		};

		Library& Courses()
		{
			static Library library;
			return library;
		}

		// Throws what is wrong with it.
		Shelf MakeShelf(int index, std::unique_ptr<CourseDesign> course)
		{
			Shelf shelf;
			course->Theme.Course = index;

			for (const CourseRoute& route : course->Routes)
			{
				shelf.Routes.push_back(MakeRoute(*course, route));
			}

			shelf.Course = std::move(course);
			return shelf;
		}

		void Replace(Library& library, int index, Shelf shelf)
		{
			Shelf& slot = library.Shelves[static_cast<std::size_t>(index)];

			if (slot.Course)
			{
				library.Old.push_back(std::move(slot));
			}

			slot = std::move(shelf);
			++library.Changes;
		}

		// Reads the files when they are others than before. With the lock.
		void Refresh(Library& library);

		std::string Load(Library& library)
		{
			std::string wrong;
			const std::uint64_t version = GetRaceFilesVersion();
			const auto files = GetRaceFiles();
			const std::vector<std::string> scenes = files ? files->List("Scenes", ".swimscene") : std::vector<std::string>();

			for (int i = 0; i < TrackCount; ++i)
			{
				try
				{
					const auto path = std::find_if(scenes.begin(), scenes.end(), [&](const std::string& scene) { return Engine::GetFileNumber(scene) == i; });

					if (path == scenes.end())
					{
						throw std::runtime_error("there is no scene " + std::to_string(i) + "_*.swimscene in Projects/TakedownRush");
					}

					std::string error;
					auto document = files->ReadScene(*path, &error);
					auto course = document ? ReadCourse(*document, error) : nullptr;

					if (!course)
					{
						throw std::runtime_error(*path + ": " + error);
					}

					course->File = *path;
					Shelf shelf = MakeShelf(i, std::move(course));
					shelf.Scene = std::make_shared<const Engine::SceneDocument>(std::move(*document));
					Replace(library, i, std::move(shelf));
				}
				catch (const std::exception& error)
				{
					wrong += (wrong.empty() ? "" : "; ") + std::string("course ") + std::to_string(i) + ": " + error.what();

					if (!library.Shelves[static_cast<std::size_t>(i)].Course)
					{
						Replace(library, i, MakeShelf(i, Oval()));
					}
				}
			}

			library.Version = version;
			return wrong;
		}

		void Refresh(Library& library)
		{
			if (library.Version != GetRaceFilesVersion())
			{
				if (const std::string wrong = Load(library); !wrong.empty() && GetRaceFiles())
				{
					std::cerr << "[Racing] " << wrong << '\n';
				}
			}
		}

	} // namespace

	void FinishCourse(CourseDesign& out)
	{
		TrackTheme& theme = out.Theme;
		theme.Name = out.Name.c_str();
		theme.Region = out.Region.c_str();
		theme.Shortcuts = static_cast<int>(out.Shortcuts.size());
		theme.Tunnels = static_cast<int>(out.Tunnels.size());
		theme.Jumps = static_cast<int>(out.Jumps.size());
	}

	std::string SetCourse(int index, std::unique_ptr<CourseDesign> course, std::shared_ptr<const Engine::SceneDocument> scene)
	{
		Library& library = Courses();
		const std::lock_guard lock(library.Lock);
		Refresh(library); // The others.

		if (const auto& before = library.Shelves[static_cast<std::size_t>(index)].Course; before && course->File.empty())
		{
			course->File = before->File;
		}

		try
		{
			Shelf shelf = MakeShelf(index, std::move(course));
			shelf.Scene = std::move(scene);
			Replace(library, index, std::move(shelf));
			return {};
		}
		catch (const std::exception& error)
		{
			return error.what();
		}
	}

	std::string CheckRoutes(const CourseDesign& course)
	{
		try
		{
			for (const CourseRoute& route : course.Routes)
			{
				MakeRoute(course, route);
			}

			return {};
		}
		catch (const std::exception& error)
		{
			return error.what();
		}
	}

	float WaterDistance(const CourseDesign& course, float x, float z, float* level, int* which)
	{
		float best = 1e9f;
		const glm::vec2 p(x, z);

		for (std::size_t w = 0; w < course.Waters.size(); ++w)
		{
			const CourseWater& water = course.Waters[w];
			const std::size_t n = water.Points.size();
			float distance = 1e9f;
			float height = 0.0f;
			bool inside = false;

			for (std::size_t i = 0; i + (water.Area ? 0 : 1) < n; ++i)
			{
				const glm::vec3& a = water.Points[i];
				const glm::vec3& b = water.Points[(i + 1) % n];
				const glm::vec2 a2(a.x, a.z);
				const glm::vec2 d(b.x - a.x, b.z - a.z);
				const float t = std::clamp(glm::dot(p - a2, d) / std::max(glm::dot(d, d), 1e-3f), 0.0f, 1.0f);
				const float here = glm::length(p - a2 - d * t);

				if (here < distance)
				{
					distance = here;
					height = glm::mix(a.y, b.y, t);
				}

				if (water.Area && (a.z > z) != (b.z > z) && x < (b.x - a.x) * (z - a.z) / (b.z - a.z) + a.x)
				{
					inside = !inside;
				}
			}

			distance = water.Area ? (inside ? -distance : distance) : distance - water.Width * 0.5f;

			if (distance < best)
			{
				best = distance;

				if (level)
				{
					*level = height;
				}

				if (which)
				{
					*which = static_cast<int>(w);
				}
			}
		}

		return best;
	}

	ZoneKind ZoneAt(const CourseDesign& course, float corner, float side)
	{
		const float count = static_cast<float>(course.Corners.size());

		for (const CourseZone& zone : course.Zones)
		{
			if (zone.Side != 0 && static_cast<float>(zone.Side) * side < 0.0f)
			{
				continue;
			}

			for (const float c : { corner, corner + count })
			{
				if (c >= zone.From && c <= zone.To)
				{
					return zone.Kind;
				}
			}
		}

		return ZoneKind::None;
	}

	const CourseDesign& GetCourse(int index)
	{
		Library& library = Courses();
		const std::lock_guard lock(library.Lock);

		Refresh(library);
		const Shelf& shelf = library.Shelves[static_cast<std::size_t>(std::max(index, 0) % TrackCount)];
		const int route = std::max(index, 0) / TrackCount;
		return route > 0 && route <= static_cast<int>(shelf.Routes.size()) ? *shelf.Routes[static_cast<std::size_t>(route - 1)] : *shelf.Course;
	}

	std::shared_ptr<const Engine::SceneDocument> GetCourseScene(int index)
	{
		Library& library = Courses();
		const std::lock_guard lock(library.Lock);
		Refresh(library);
		return library.Shelves[static_cast<std::size_t>(std::max(index, 0) % TrackCount)].Scene;
	}

	std::uint64_t GetCoursesVersion()
	{
		Library& library = Courses();
		const std::lock_guard lock(library.Lock);
		Refresh(library);
		return library.Changes.load();
	}

	bool IsSameCourse(const CourseDesign& a, const CourseDesign& b, bool exceptSky)
	{
		TrackTheme x = a.Theme;
		TrackTheme y = b.Theme;
		x.Name = x.Region = y.Name = y.Region = nullptr; // Compared as text below.
		x.Course = y.Course = 0;

		if (exceptSky)
		{
			for (TrackTheme* theme : { &x, &y })
			{
				const TrackTheme plain;
				theme->SkyZenith = theme->SkyHorizon = theme->SunColor = theme->Fog = glm::vec3(0.0f);
				theme->SunElevation = plain.SunElevation;
				theme->SunAzimuth = plain.SunAzimuth;
				theme->SunStrength = plain.SunStrength;
				theme->Fill = plain.Fill;
				theme->FogDensity = plain.FogDensity;
				theme->Exposure = plain.Exposure;
				theme->Saturation = plain.Saturation;
				theme->Clouds = plain.Clouds;
				theme->Temperature = plain.Temperature;
				theme->Snow = plain.Snow;
			}
		}

		return x == y && a.Name == b.Name && a.Region == b.Region && a.Start == b.Start && a.Photo == b.Photo && a.Corners == b.Corners &&
			a.Jumps == b.Jumps && a.Tunnels == b.Tunnels && a.TunnelName == b.TunnelName && a.Shortcuts == b.Shortcuts && a.Roads == b.Roads &&
			a.Routes == b.Routes && a.RouteName == b.RouteName && a.Zones == b.Zones && a.Waters == b.Waters && a.Hills == b.Hills &&
			a.Landmarks == b.Landmarks && a.Relief == b.Relief && a.Boards == b.Boards && a.Targets == b.Targets;
	}

	int GetRouteCount(int course) { return 1 + static_cast<int>(GetCourse(course % TrackCount).Routes.size()); }

	std::string ReloadCourses()
	{
		Library& library = Courses();
		const std::lock_guard lock(library.Lock);
		return Load(library);
	}

	const TrackTheme& GetTrackTheme(int index)
	{
		return GetCourse(index).Theme;
	}

} // namespace TakedownRush
