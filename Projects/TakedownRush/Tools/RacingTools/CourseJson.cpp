#include "CourseJson.h"

#include "Racing/Byways.h"

#include "Engine/Systems/Tooling/Json.h"

#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace TakedownRush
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

		std::unique_ptr<CourseDesign> ReadText(const std::filesystem::path& file)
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

			FinishCourse(*out);
			return out;
		}

	} // namespace

	std::unique_ptr<CourseDesign> ReadCourseText(const std::filesystem::path& file)
	{
		return ReadText(file);
	}

} // namespace TakedownRush
