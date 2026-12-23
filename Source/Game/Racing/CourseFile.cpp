#include "Game/Racing/CourseFile.h"
#include "Game/Racing/Byways.h"

#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace Game::Racing
{

	namespace
	{
		using Swim::Tooling::Json;

		const Json& Need(const Json& j, const char* key)
		{
			const Json* found = j.Find(key);

			if (!found)
			{
				throw std::runtime_error(std::string("\"") + key + "\" is missing");
			}

			return *found;
		}

		float Number(const Json& j, const char* key, float fallback)
		{
			const Json* found = j.Find(key);
			return found ? static_cast<float>(found->AsNumber(fallback)) : fallback;
		}

		bool Flag(const Json& j, const char* key, bool fallback)
		{
			const Json* found = j.Find(key);
			return found ? found->AsBool(fallback) : fallback;
		}

		std::string Text(const Json& j, const char* key, const char* fallback = "")
		{
			const Json* found = j.Find(key);
			return found && found->IsString() ? found->AsString() : fallback;
		}

		glm::vec2 Point(const Json& j)
		{
			if (!j.IsArray() || j.Size() < 2)
			{
				throw std::runtime_error("a point is written [x, z]");
			}

			return { static_cast<float>(j[0].AsNumber()), static_cast<float>(j[1].AsNumber()) };
		}

		// [x, z] or [x, z, height] as x, height, z.
		glm::vec3 Point3(const Json& j, float height)
		{
			const glm::vec2 p = Point(j);
			return { p.x, j.Size() > 2 ? static_cast<float>(j[2].AsNumber()) : height, p.y };
		}

		glm::vec3 Color(const Json& j, const char* key)
		{
			const Json& c = Need(j, key);

			if (!c.IsArray() || c.Size() != 3)
			{
				throw std::runtime_error(std::string("\"") + key + "\" is a colour: [r, g, b]");
			}

			return { static_cast<float>(c[0].AsNumber()), static_cast<float>(c[1].AsNumber()), static_cast<float>(c[2].AsNumber()) };
		}

		template <typename T> T Pick(const std::string& word, const std::map<std::string, T>& words, const char* what)
		{
			const auto found = words.find(word);

			if (found == words.end())
			{
				throw std::runtime_error(std::string("unknown ") + what + " \"" + word + "\"");
			}

			return found->second;
		}

		template <typename F> void Each(const Json& j, const char* key, F&& f)
		{
			if (const Json* list = j.Find(key))
			{
				for (std::size_t i = 0; i < list->Size(); ++i)
				{
					f((*list)[i]);
				}
			}
		}

		void Finish(CourseDesign& out);

		std::unique_ptr<CourseDesign> Read(const std::filesystem::path& file)
		{
			static const std::map<std::string, Scenery> kinds{ { "city", Scenery::City }, { "harbor", Scenery::Harbor }, { "canyon", Scenery::Canyon },
				{ "alpine", Scenery::Alpine }, { "eastern", Scenery::Eastern }, { "tropical", Scenery::Tropical }, { "refinery", Scenery::Refinery },
				{ "forest", Scenery::Forest }, { "italian", Scenery::Italian }, { "freeway", Scenery::Freeway } };
			static const std::map<std::string, ZoneKind> zones{ { "open", ZoneKind::Open }, { "dense", ZoneKind::Dense }, { "park", ZoneKind::Park },
				{ "plaza", ZoneKind::Plaza }, { "cliff", ZoneKind::Cliff }, { "village", ZoneKind::Village }, { "woods", ZoneKind::Woods },
				{ "works", ZoneKind::Works } };
			std::ifstream in(file, std::ios::binary);
			std::stringstream text;
			text << in.rdbuf();
			const Json j = Json::Parse(text.str());
			auto out = std::make_unique<CourseDesign>();
			out->File = file.filename().string();
			out->Name = Text(j, "name", "Unnamed");
			out->Region = Text(j, "region");
			TrackTheme& theme = out->Theme;
			theme.Kind = Pick(Text(j, "scenery"), kinds, "scenery");
			theme.Seed = static_cast<std::uint32_t>(Number(j, "seed", 1.0f));
			theme.LanesPerSide = static_cast<int>(Number(j, "lanesPerSide", 2.0f));
			theme.LaneWidth = Number(j, "laneWidth", 4.2f);
			theme.Night = Flag(j, "night", false);
			theme.Rain = Number(j, "rain", 0.0f);
			theme.Snow = Number(j, "snow", 0.0f);
			const Json& look = Need(j, "look");
			theme.SkyZenith = Color(look, "zenith");
			theme.SkyHorizon = Color(look, "horizon");
			theme.SunColor = Color(look, "sun");
			theme.SunElevation = Number(look, "sunElevation", 30.0f);
			theme.SunAzimuth = Number(look, "sunAzimuth", 0.0f);
			theme.SunStrength = Number(look, "sunStrength", 1.0f);
			theme.Fill = Number(look, "fill", 1.0f);
			theme.Fog = Color(look, "haze");
			theme.FogDensity = Number(look, "hazeDensity", 0.001f);
			theme.Ground = Color(look, "ground");
			theme.Wall = Color(look, "wall");
			theme.Accent = Color(look, "accent");
			theme.Exposure = Number(look, "exposure", 0.0f);
			theme.Saturation = Number(look, "saturation", 1.0f);
			theme.Clouds = Number(look, "clouds", 0.4f);
			theme.Temperature = Number(look, "temperature", 0.0f);
			out->Start = Number(j, "start", 0.5f);
			out->Photo = Number(j, "photo", 0.0f);
			Each(j, "corners", [&](const Json& c)
				{
					// [x, z, height, radius]
					CourseCorner corner;
					corner.At = Point(c);
					corner.Height = c.Size() > 2 ? static_cast<float>(c[2].AsNumber()) : 0.0f;
					corner.Radius = c.Size() > 3 ? static_cast<float>(c[3].AsNumber()) : 100.0f;
					out->Corners.push_back(corner);
				});

			if (out->Corners.size() < 4)
			{
				throw std::runtime_error("a course needs at least 4 corners");
			}

			const auto jump = [&](const Json& c) { return CourseJump{ Number(c, "at", 0.0f), Number(c, "height", 3.4f), Number(c, "gap", 0.0f), Text(c, "piece"), Text(c, "name"), Number(c, "camera", 1.0f) < 0.0f ? -1 : 1, c.Find("film") ? Point3(*c.Find("film"), 0.0f) : glm::vec3(13.0f, 2.2f, 1.0f) }; };
			Each(j, "jumps", [&](const Json& c) { out->Jumps.push_back(jump(c)); });
			Each(j, "tunnels", [&](const Json& c) { out->Tunnels.push_back({ Number(c, "from", 0.0f), Number(c, "to", 0.0f) }); });
			Each(j, "shortcuts", [&](const Json& c)
				{
					CourseShortcut cut;
					cut.From = Number(c, "from", 0.0f);
					cut.To = Number(c, "to", 0.0f);
					cut.Covered = Flag(c, "covered", false);
					cut.Jump = Number(c, "jump", -1.0f);
					Each(c, "via", [&](const Json& p) { cut.Via.push_back(Point(p)); });
					const std::string style = Text(c, "style");

					for (int k = 0; k <= static_cast<int>(WayStyle::Yard); ++k)
					{
						cut.Style = style == WayName(static_cast<WayStyle>(k)) ? static_cast<WayStyle>(k) : cut.Style;
					}

					out->Shortcuts.push_back(std::move(cut));
				});
			Each(j, "roads", [&](const Json& c)
				{
					CourseRoad road;
					road.From = Number(c, "from", 0.0f);
					road.To = Number(c, "to", -1.0f);
					road.Radius = Number(c, "radius", 80.0f);
					Each(c, "via", [&](const Json& p) { road.Via.push_back(Point(p)); });
					Each(c, "jumps", [&](const Json& p) { road.Jumps.push_back(jump(p)); });
					out->Roads.push_back(std::move(road));
				});
			Each(j, "routes", [&](const Json& c)
				{
					CourseRoute route;
					route.Name = Text(c, "name", "Alternate");
					Each(c, "roads", [&](const Json& p) { route.Roads.push_back(static_cast<int>(p.AsNumber())); });
					out->Routes.push_back(std::move(route));
				});
			out->TunnelName = Text(j, "tunnelName");
			out->RouteName = Text(j, "route", "Classic");
			Each(j, "boards", [&](const Json& p) { out->Boards.push_back(Point(p)); });
			Each(j, "targets", [&](const Json& c)
				{
					if (const Json* at = c.Find("at"))
					{
						out->Targets.push_back({ Point(*at), Text(c, "name") });
					}
				});
			Each(j, "zones", [&](const Json& c)
				{
					const std::string side = Text(c, "side", "both");
					out->Zones.push_back({ Number(c, "from", 0.0f), Number(c, "to", 0.0f), side == "left" ? -1 : side == "right" ? 1 : 0,
						Pick(Text(c, "kind"), zones, "zone kind") });
				});
			Each(j, "water", [&](const Json& c)
				{
					CourseWater water;
					water.Area = Flag(c, "area", false);
					water.Wet = Flag(c, "wet", true);
					water.Width = Number(c, "width", 30.0f);
					water.Bank = Number(c, "bank", 20.0f);
					water.Depth = Number(c, "depth", 6.0f);
					water.Waves = Number(c, "waves", 0.0f);
					const float level = Number(c, "level", -3.0f);
					Each(c, "points", [&](const Json& p) { water.Points.push_back(Point3(p, level)); });
					out->Waters.push_back(std::move(water));
				});
			Each(j, "hills", [&](const Json& c)
				{ out->Hills.push_back({ Point(Need(c, "at")), Number(c, "radius", 100.0f), Number(c, "height", 30.0f), Number(c, "steep", 0.0f) }); });
			Each(j, "landmarks", [&](const Json& c)
				{
					CourseLandmark mark;
					mark.Kind = Text(c, "kind");
					mark.At = c.Find("at") ? Point(*c.Find("at")) : glm::vec2(0.0f);
					mark.Yaw = Number(c, "yaw", 0.0f);
					mark.Size = Number(c, "size", 1.0f);
					mark.Speed = Number(c, "speed", 0.0f);
					Each(c, "path", [&](const Json& p) { mark.Path.push_back(Point3(p, 0.0f)); });
					out->Landmarks.push_back(std::move(mark));
				});

			if (const Json* r = j.Find("relief"))
			{
				CourseRelief& relief = out->Relief;
				relief.Rough = Number(*r, "rough", relief.Rough);
				relief.Rise = Number(*r, "rise", relief.Rise);
				relief.From = Number(*r, "from", relief.From);
				relief.To = Number(*r, "to", relief.To);
				relief.Horizon = Number(*r, "horizon", relief.Horizon);
				relief.Sharp = Number(*r, "sharp", relief.Sharp);
			}

			Finish(*out);
			return out;
		}

		void Finish(CourseDesign& out)
		{
			TrackTheme& theme = out.Theme;
			theme.Name = out.Name.c_str();
			theme.Region = out.Region.c_str();
			theme.Shortcuts = static_cast<int>(out.Shortcuts.size());
			theme.Tunnels = static_cast<int>(out.Tunnels.size());
			theme.Jumps = static_cast<int>(out.Jumps.size());
		}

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
				return CourseCorner{ glm::mix(p.At, q.At, t), glm::mix(p.Height, q.Height, t), road.Radius };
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

			Finish(*out);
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

		struct Library
		{
			std::mutex Lock;
			std::array<std::unique_ptr<CourseDesign>, TrackCount> Courses;
			std::array<std::vector<std::unique_ptr<CourseDesign>>, TrackCount> Routes; // From route 1 on.
			std::vector<std::unique_ptr<CourseDesign>> Old; // Something may still point at them.
			bool Loaded = false;
		};

		Library& Shelf()
		{
			static Library library;
			return library;
		}

		std::string Load(Library& library)
		{
			std::string wrong;
			const std::filesystem::path folder = CourseFolder();

			for (int i = 0; i < TrackCount; ++i)
			{
				auto& slot = library.Courses[static_cast<std::size_t>(i)];

				try
				{
					std::filesystem::path file;
					const std::string prefix = std::to_string(i) + "_";

					if (!folder.empty())
					{
						for (const auto& entry : std::filesystem::directory_iterator(folder))
						{
							if (entry.path().extension() == ".json" && entry.path().filename().string().rfind(prefix, 0) == 0)
							{
								file = entry.path();
							}
						}
					}

					if (file.empty())
					{
						throw std::runtime_error("no " + prefix + "*.json in Assets/Racing/Tracks");
					}

					auto course = Read(file);
					course->Theme.Course = i;
					std::vector<std::unique_ptr<CourseDesign>> routes;

					for (const CourseRoute& route : course->Routes)
					{
						routes.push_back(MakeRoute(*course, route));
					}

					auto& others = library.Routes[static_cast<std::size_t>(i)];

					for (auto& old : others)
					{
						library.Old.push_back(std::move(old));
					}

					others = std::move(routes);

					if (slot)
					{
						library.Old.push_back(std::move(slot));
					}

					slot = std::move(course);
				}
				catch (const std::exception& error)
				{
					wrong += (wrong.empty() ? "" : "; ") + std::string("course ") + std::to_string(i) + ": " + error.what();

					if (!slot)
					{
						slot = Oval();
						slot->Theme.Course = i;
					}
				}
			}

			library.Loaded = true;
			return wrong;
		}

	} // namespace

	std::filesystem::path CourseFolder()
	{
		// From the program and from where it was started, upward: a build folder is inside the
		// repository, a shipped game has Assets beside it.
		std::vector<std::filesystem::path> starts;
#ifdef _WIN32
		wchar_t path[1024]{};

		if (GetModuleFileNameW(nullptr, path, 1024) > 0)
		{
			starts.push_back(std::filesystem::path(path).parent_path());
		}
#endif
		std::error_code error;
		starts.push_back(std::filesystem::current_path(error));

		for (std::filesystem::path at : starts)
		{
			for (int up = 0; up < 8 && !at.empty(); ++up)
			{
				const auto folder = at / "Assets" / "Racing" / "Tracks";

				if (std::filesystem::is_directory(folder, error))
				{
					return folder;
				}

				if (at == at.parent_path())
				{
					break;
				}

				at = at.parent_path();
			}
		}

		return {};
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
		Library& library = Shelf();
		const std::lock_guard lock(library.Lock);

		if (!library.Loaded)
		{
			if (const std::string wrong = Load(library); !wrong.empty())
			{
				std::cerr << "[Racing] " << wrong << '\n';
			}
		}

		const int course = std::max(index, 0) % TrackCount;
		const auto& routes = library.Routes[static_cast<std::size_t>(course)];
		const int route = std::max(index, 0) / TrackCount;
		return route > 0 && route <= static_cast<int>(routes.size()) ? *routes[static_cast<std::size_t>(route - 1)] : *library.Courses[static_cast<std::size_t>(course)];
	}

	int GetRouteCount(int course) { return 1 + static_cast<int>(GetCourse(course % TrackCount).Routes.size()); }

	std::string ReloadCourses()
	{
		Library& library = Shelf();
		const std::lock_guard lock(library.Lock);
		return Load(library);
	}

	const TrackTheme& GetTrackTheme(int index)
	{
		return GetCourse(index).Theme;
	}

} // namespace Game::Racing
