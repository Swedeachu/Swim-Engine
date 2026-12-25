#include "Racing/CourseScene.h"

#include "Engine/Components/Spline.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace TakedownRush
{

	using Engine::ComponentRecord;
	using Engine::EntityRecord;
	using Engine::FieldFlags;
	using Engine::SceneDocument;
	using Engine::Spline;
	using Engine::TypeDesc;
	using Engine::TypeRegistry;

	namespace
	{

		// The generators' word for it, and how people read it. In the order of the enums.
		struct Word
		{
			const char* Name;
			const char* Shown;
		};

		constexpr Word Pieces[] = { { "", "None" }, { "airliner", "Airliner" }, { "avalanche", "Avalanche" }, { "circus", "Circus" }, { "dragon", "Dragon" },
			{ "filmset", "Film Set" }, { "inferno", "Inferno" }, { "kraken", "Kraken" }, { "saws", "Saws" }, { "shark", "Shark" }, { "train", "Train" } };
		constexpr Word Landmarks[] = { { "arch", "Arch" }, { "balloon", "Balloon" }, { "blimp", "Blimp" }, { "cablecar", "Cable Car" }, { "castle", "Castle" },
			{ "church", "Church" }, { "dragon", "Dragon" }, { "ferris", "Ferris Wheel" }, { "firering", "Fire Ring" }, { "firetower", "Fire Tower" },
			{ "gantrycrane", "Gantry Crane" }, { "gasstation", "Gas Station" }, { "helicopter", "Helicopter" }, { "lighthouse", "Lighthouse" },
			{ "obelisk", "Obelisk" }, { "pagoda", "Pagoda" }, { "plane", "Plane" }, { "refinery", "Refinery" }, { "sawmill", "Sawmill" }, { "sharks", "Sharks" },
			{ "ship", "Ship" }, { "stadium", "Stadium" }, { "tower", "Tower" }, { "train", "Train" }, { "turbine", "Turbine" }, { "watertower", "Water Tower" },
			{ "windmill", "Windmill" }, { "yacht", "Yacht" } };
		static_assert(std::size(Pieces) == static_cast<std::size_t>(JumpPiece::Train) + 1);
		static_assert(std::size(Landmarks) == static_cast<std::size_t>(LandmarkKind::Yacht) + 1);

		template <std::size_t N> std::vector<std::string> Shown(const Word (&words)[N])
		{
			std::vector<std::string> names;

			for (const Word& word : words)
			{
				names.push_back(word.Shown);
			}

			return names;
		}

		template <typename E, std::size_t N> E Find(const Word (&words)[N], const std::string& name)
		{
			for (std::size_t i = 0; i < N; ++i)
			{
				if (name == words[i].Name)
				{
					return static_cast<E>(i);
				}
			}

			throw std::runtime_error("there is no \"" + name + "\"");
		}

		template <typename T> void AddJumpFields(Engine::TypeBuilder<T> type)
		{
			type.Field("Height", &RaceJump::Height, { .Tooltip = "Of the lip over the road, metres.", .Min = 0.5, .Max = 12.0 })
				.Field("Gap", &RaceJump::Gap, { .Tooltip = "Metres without a road behind the lip. 0: a crest to fly off.", .Min = 0.0, .Max = 160.0 })
				.Field("Piece", &RaceJump::Piece, { .Tooltip = "What goes on in the gap.", .Choices = Shown(Pieces) })
				.Field("Title", &RaceJump::Title, { .Tooltip = "What the jump is called." })
				.Field("Camera", &RaceJump::Camera, { .Tooltip = "The side racing_tour takes its pictures of the flight from.", .Choices = { "Left", "Right" } })
				.Field("Film", &RaceJump::Film, { .Tooltip = "That camera: metres past the gap's middle, how high, and how high it looks." });
		}

		// The engine's types and these, for reading records without an editor or a player.
		const TypeRegistry& Types()
		{
			struct Known : TypeRegistry
			{
				Known()
				{
					Engine::RegisterEngineTypes(*this);
					RegisterCourseTypes(*this);
				}
			};

			static const Known types;
			return types;
		}

		// False when the entity has none.
		template <typename T> bool Read(const EntityRecord& entity, const char* name, T& out)
		{
			return Engine::ReadComponent(Types(), entity, name, &out);
		}

		template <typename T> void Put(EntityRecord& entity, const char* name, const T& value)
		{
			const TypeDesc* type = Types().Find(name);
			entity.Components.push_back({ name, type->Options.Version, type->Read(&value) });
		}

		// Which way it faces, in degrees. The number in the file where nothing else turns it: a trip
		// through a quaternion makes 14.000001 of 14.
		float YawOf(const SceneDocument& document, const EntityRecord& entity)
		{
			const auto degrees = [](const EntityRecord& record)
			{
				const ComponentRecord* transform = record.Find("Transform");
				const Engine::Value* rotation = transform ? Engine::FindField(transform->Fields, "Rotation") : nullptr;
				const auto numbers = rotation ? rotation->AsVector() : std::array<float, 4>{};
				return glm::vec3(numbers[0], numbers[1], numbers[2]);
			};
			const glm::vec3 own = degrees(entity);
			bool plain = own.x == 0.0f && own.z == 0.0f;

			for (const EntityRecord* at = document.Find(entity.Parent); at && entity.Parent; at = at->Parent ? document.Find(at->Parent) : nullptr)
			{
				plain = plain && degrees(*at) == glm::vec3(0.0f);
			}

			const glm::vec3 forward(Engine::GetWorldMatrix(document, entity)[2]);
			return plain ? own.y : glm::degrees(std::atan2(forward.x, forward.z));
		}

		// The points of the entity's spline in the world.
		std::vector<glm::vec3> PointsOf(const SceneDocument& document, const EntityRecord& entity, Spline* out = nullptr)
		{
			Spline spline;
			Read(entity, "Spline", spline);
			const glm::mat4 world = Engine::GetWorldMatrix(document, entity);

			for (glm::vec3& point : spline.Points)
			{
				point = glm::vec3(world * glm::vec4(point, 1.0f));
			}

			std::vector<glm::vec3> points = spline.Points;

			if (out)
			{
				*out = std::move(spline);
			}

			return points;
		}

		std::vector<glm::vec2> Flat(const std::vector<glm::vec3>& points)
		{
			std::vector<glm::vec2> flat;

			for (const glm::vec3& point : points)
			{
				flat.push_back({ point.x, point.z });
			}

			return flat;
		}

		const EntityRecord* FindCourse(const SceneDocument& document)
		{
			const EntityRecord* found = nullptr;

			for (const EntityRecord& entity : document.GetEntities())
			{
				if (entity.Find("Race Course") && document.IsEnabled(entity.Id))
				{
					if (found)
					{
						throw std::runtime_error("there are two courses, " + found->Name + " and " + entity.Name);
					}

					found = &entity;
				}
			}

			return found;
		}

		CourseJump ToJump(const RaceJump& jump)
		{
			return { jump.At, jump.Height, jump.Gap, Pieces[static_cast<std::size_t>(jump.Piece)].Name, jump.Title, jump.Camera == FilmSide::Left ? -1 : 1, jump.Film };
		}

		template <typename T> T FromJump(const CourseJump& jump)
		{
			T out;
			out.At = jump.At;
			out.Height = jump.Height;
			out.Gap = jump.Gap;
			out.Piece = Find<JumpPiece>(Pieces, jump.Piece);
			out.Title = jump.Name;
			out.Camera = jump.Camera < 0 ? FilmSide::Left : FilmSide::Right;
			out.Film = jump.Film;
			return out;
		}

		void ReadLook(const EntityRecord& settings, TrackTheme& theme, CourseRelief& relief)
		{
			CourseLook look;
			CourseLand land;
			Read(settings, "Course Look", look);
			Read(settings, "Course Land", land);
			theme.Kind = land.Kind;
			theme.Seed = land.Seed;
			relief = land.Relief;
			theme.Night = look.Night;
			theme.Rain = look.Rain;
			theme.Snow = look.Snow;
			theme.SkyZenith = look.SkyZenith;
			theme.SkyHorizon = look.SkyHorizon;
			theme.SunColor = look.SunColor;
			theme.SunElevation = look.SunElevation;
			theme.SunAzimuth = look.SunAzimuth;
			theme.SunStrength = look.SunStrength;
			theme.Fill = look.Fill;
			theme.Fog = look.Haze;
			theme.FogDensity = look.HazeDensity;
			theme.Ground = look.Ground;
			theme.Wall = look.Wall;
			theme.Accent = look.Accent;
			theme.Exposure = look.Exposure;
			theme.Saturation = look.Saturation;
			theme.Clouds = look.Clouds;
			theme.Temperature = look.Temperature;
		}

		// What a place along the course can be: from 0 to its number of points, and round once more
		// for the ends of what lies across the start.
		void CheckPlace(const EntityRecord& entity, float place, std::size_t points, const char* what)
		{
			if (!(place >= 0.0f) || place > static_cast<float>(points) * 2.0f)
			{
				throw std::runtime_error(entity.Name + ": \"" + what + "\" is not on the course");
			}
		}

	} // namespace

	void RegisterCourseTypes(TypeRegistry& types)
	{
		const auto place = [](const char* tip, double low = 0.0)
		{
			return Engine::FieldOptions{ .Tooltip = std::string(tip) + " Drag its mark along the course.", .Min = low, .Step = 0.01, .Flags = FieldFlags::Place };
		};
		types.Component<RaceCourse>("Race Course", { .Category = "Race", .Tooltip = "A course to race on. Its road is the closed Spline of the same entity; the points' heights are the road's.",
			.Replaces = { "Game Scene", "Sky", "Look" } })
			.Field("Name", &RaceCourse::Name, { .Tooltip = "On the menu." })
			.Field("Region", &RaceCourse::Region)
			.Field("RouteName", &RaceCourse::RouteName, { .Label = "Route", .Tooltip = "What this way round is called; the others are Race Route entities." })
			.Field("LanesPerSide", &RaceCourse::LanesPerSide, { .Min = 1, .Max = 5 })
			.Field("LaneWidth", &RaceCourse::LaneWidth, { .Tooltip = "Metres. The road is this times the lanes, and 7.2 m of shoulders.", .Min = 3.0, .Max = 7.0 })
			.Field("Start", &RaceCourse::Start, place("Where the grid stands: the line, and the cars behind it."))
			.Field("Photo", &RaceCourse::Photo, { .Tooltip = "Metres along the course where racing_tour takes its picture.", .Min = 0.0, .Step = 1.0 })
			.Field("TunnelName", &RaceCourse::TunnelName, { .Tooltip = "In lights over the way into the tunnel." });
		auto roadJump = types.Component<RaceJump>("Road Jump", { .Category = "Race", .Tooltip = "A ramp on the course it stands under." });
		roadJump.Field("At", &RaceJump::At, place("Where the lip is."));
		AddJumpFields(roadJump);
		auto sideJump = types.Component<SideRoadJump>("Side Road Jump", { .Category = "Race", .Tooltip = "A ramp on the side road it stands under, when a route races it." });
		sideJump.Field("At", &RaceJump::At, { .Tooltip = "How far along the side road, 0 to 1.", .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider });
		AddJumpFields(sideJump);
		types.Component<RaceTunnel>("Tunnel", { .Category = "Race", .Tooltip = "A roofed stretch of the course." })
			.Field("From", &RaceTunnel::From, place("Where it begins."))
			.Field("To", &RaceTunnel::To, place("Where it ends."));
		types.Component<RaceShortcut>("Shortcut", { .Category = "Race", .Tooltip = "A way off the course and back. The points of its Spline are what it goes by." })
			.Field("From", &RaceShortcut::From, place("Where it leaves the course."))
			.Field("To", &RaceShortcut::To, place("Where it comes back."))
			.Field("Style", &RaceShortcut::Style, { .Tooltip = "What it runs through.", .Choices = { "Street", "Market", "Stairs", "Dirt", "Workshop", "Boardwalk", "Yard" } })
			.Field("Covered", &RaceShortcut::Covered, { .Tooltip = "Roofed all the way." })
			.Field("HasJump", &RaceShortcut::HasJump)
			.Field("JumpAlong", &RaceShortcut::JumpAlong, { .Tooltip = "How far along it the jump is, 0 to 1.", .Min = 0.0, .Max = 1.0, .OnlyWhen = "HasJump", .OnlyValues = { "true" }, .Flags = FieldFlags::Slider });
		types.Component<RaceSideRoad>("Side Road", { .Category = "Race", .Tooltip = "A road off the course, shut unless a Race Route takes it. The points of its Spline are what it goes by." })
			.Field("From", &RaceSideRoad::From, place("Where it leaves the course."))
			.Field("Joins", &RaceSideRoad::Joins, { .Tooltip = "It comes back to the course. Off: it runs away into the distance, and no route can take it." })
			.Field("To", &RaceSideRoad::To, [&] { auto options = place("Where it comes back."); options.OnlyWhen = "Joins"; options.OnlyValues = { "true" }; return options; }())
			.Field("Radius", &RaceSideRoad::Radius, { .Tooltip = "Of its bends, metres.", .Min = 20.0, .Max = 600.0 });
		types.Component<RaceRoute>("Race Route", { .Category = "Race", .Tooltip = "Another way round the course: it takes these side roads, and what they pass by is shut." })
			.Field("Title", &RaceRoute::Title, { .Tooltip = "On the menu." })
			.Field("Roads", &RaceRoute::Roads);
		types.Component<RaceZone>("Roadside", { .Category = "Race", .Tooltip = "What stands beside a stretch of the course." })
			.Field("From", &RaceZone::From, place("Where it begins."))
			.Field("To", &RaceZone::To, place("Where it ends."))
			.Field("Side", &RaceZone::Side, { .Tooltip = "Seen along the course.", .Choices = { "Both", "Left", "Right" } })
			.Field("Kind", &RaceZone::Kind, { .Choices = { "None", "Open", "Dense", "Park", "Plaza", "Cliff", "Village", "Woods", "Works" } });
		types.Component<RaceWater>("Course Water", { .Category = "Race", .Tooltip = "Water in the land: inside the entity's Spline when that is closed, a river of its width when not." })
			.Field("Wet", &RaceWater::Wet, { .Tooltip = "Off: a dry gorge, canal or pit." })
			.Field("Bank", &RaceWater::Bank, { .Tooltip = "Metres until the ground is up again.", .Min = 1.0, .Max = 400.0 })
			.Field("Depth", &RaceWater::Depth, { .Min = 0.0, .Max = 120.0 })
			.Field("Waves", &RaceWater::Waves, { .Tooltip = "Above 0 it is open sea: how far its big waves come up, metres.", .Min = 0.0, .Max = 6.0 });
		types.Component<RaceHill>("Course Hill", { .Category = "Race", .Tooltip = "A hill in the land, where the entity stands." })
			.Field("Radius", &RaceHill::Radius, { .Min = 5.0, .Max = 3000.0, .Step = 1.0 })
			.Field("Height", &RaceHill::Height, { .Min = -200.0, .Max = 1000.0, .Step = 0.5 })
			.Field("Steep", &RaceHill::Steep, { .Tooltip = "0 a round hill, 1 a table mountain.", .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider });
		types.Component<RaceLandmark>("Landmark", { .Category = "Race", .Tooltip = "Something to see. It stands on the ground where the entity is, or goes along the entity's Spline." })
			.Field("Kind", &RaceLandmark::Kind, { .Choices = Shown(Landmarks) })
			.Field("Size", &RaceLandmark::Size, { .Min = 0.1, .Max = 10.0 })
			.Field("Speed", &RaceLandmark::Speed, { .Tooltip = "Metres a second along its Spline.", .Min = 0.0, .Max = 200.0 });
		types.Component<RaceSpot>("Race Spot", { .Category = "Race", .Tooltip = "Something to find on the course." })
			.Field("Kind", &RaceSpot::Kind, { .Tooltip = "Billboard: to smash; it goes on the nearest road. Takedown: where a takedown counts extra, at the nearest barrier.", .Choices = { "Billboard", "Takedown" } })
			.Field("Title", &RaceSpot::Title, { .OnlyWhen = "Kind", .OnlyValues = { "Takedown" } });

		types.Setting<CourseLook>("Course Look", { .Category = "Race", .Tooltip = "Sky, sun, weather and colours of the course.", .OnlyWith = "Race Course" })
			.Field("Night", &CourseLook::Night)
			.Field("Rain", &CourseLook::Rain, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Snow", &CourseLook::Snow, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("SkyZenith", &CourseLook::SkyZenith, { .Flags = FieldFlags::Color })
			.Field("SkyHorizon", &CourseLook::SkyHorizon, { .Flags = FieldFlags::Color })
			.Field("SunColor", &CourseLook::SunColor, { .Flags = FieldFlags::Color })
			.Field("SunElevation", &CourseLook::SunElevation, { .Tooltip = "Degrees over the horizon.", .Min = -10.0, .Max = 90.0 })
			.Field("SunAzimuth", &CourseLook::SunAzimuth, { .Tooltip = "Degrees." })
			.Field("SunStrength", &CourseLook::SunStrength, { .Min = 0.0, .Step = 0.01 })
			.Field("Fill", &CourseLook::Fill, { .Tooltip = "Light in the shadows.", .Min = 0.0, .Step = 0.01 })
			.Field("Haze", &CourseLook::Haze, { .Flags = FieldFlags::Color })
			.Field("HazeDensity", &CourseLook::HazeDensity, { .Min = 0.0, .Max = 0.1, .Step = 0.00002 })
			.Field("Ground", &CourseLook::Ground, { .Tooltip = "Tints the ground.", .Flags = FieldFlags::Color })
			.Field("Wall", &CourseLook::Wall, { .Flags = FieldFlags::Color })
			.Field("Accent", &CourseLook::Accent, { .Tooltip = "Signs, stripes and lights.", .Flags = FieldFlags::Color })
			.Field("Exposure", &CourseLook::Exposure, { .Tooltip = "Stops.", .Step = 0.01 })
			.Field("Saturation", &CourseLook::Saturation, { .Min = 0.0, .Max = 2.0 })
			.Field("Clouds", &CourseLook::Clouds, { .Tooltip = "0 a clear sky, 1 overcast.", .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Temperature", &CourseLook::Temperature, { .Step = 0.01 });
		types.Setting<CourseLand>("Course Land", { .Category = "Race", .Tooltip = "The country the course runs through.", .OnlyWith = "Race Course" })
			.Field("Scenery", &CourseLand::Kind, { .Choices = { "City", "Harbor", "Canyon", "Alpine", "Eastern", "Tropical", "Refinery", "Forest", "Italian", "Freeway" } })
			.Field("Seed", &CourseLand::Seed, { .Tooltip = "Another number scatters the scenery another way." })
			.Field("Rough", [](CourseLand& l) -> float& { return l.Relief.Rough; }, { .Tooltip = "Small ups and downs beside the road, metres.", .Min = 0.0 })
			.Field("Rise", [](CourseLand& l) -> float& { return l.Relief.Rise; }, { .Tooltip = "How much higher the land is far from the road." })
			.Field("RiseFrom", [](CourseLand& l) -> float& { return l.Relief.From; }, { .Tooltip = "Metres from the road where it starts to rise...", .Min = 0.0, .Step = 1.0 })
			.Field("RiseTo", [](CourseLand& l) -> float& { return l.Relief.To; }, { .Tooltip = "...and where it is up.", .Min = 1.0, .Step = 1.0 })
			.Field("Horizon", [](CourseLand& l) -> float& { return l.Relief.Horizon; }, { .Tooltip = "Height of the range on the horizon.", .Min = 0.0, .Step = 1.0 })
			.Field("Sharp", [](CourseLand& l) -> float& { return l.Relief.Sharp; }, { .Tooltip = "0 rolling, 1 peaks.", .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider });
		types.Setting<RaceRules>("Race Rules", { .Category = "Race", .Tooltip = "The event Play starts here. What is chosen on the game's menu goes before it.", .OnlyWith = "Race Course" })
			.Field("Laps", &RaceRules::Laps, { .Min = 1, .Max = 20 })
			.Field("Opponents", &RaceRules::Opponents, { .Min = 0, .Max = 5 })
			.Field("TakedownTarget", &RaceRules::TakedownTarget, { .Tooltip = "For Road Rage.", .Min = 1, .Max = 100 })
			.Field("Traffic", &RaceRules::Traffic, { .Tooltip = "1 is as usual, 0 empty roads.", .Min = 0.0, .Max = 2.0 });
	}

	bool HasCourse(const SceneDocument& document)
	{
		return std::any_of(document.GetEntities().begin(), document.GetEntities().end(), [](const EntityRecord& entity) { return entity.Find("Race Course") != nullptr; });
	}

	RaceRules ReadRules(const SceneDocument& document)
	{
		RaceRules rules;
		Read(document.Settings, "Race Rules", rules);
		return rules;
	}

	std::unique_ptr<CourseDesign> ReadCourse(const SceneDocument& document, std::string& error)
	{
		try
		{
			const EntityRecord* root = FindCourse(document);

			if (!root)
			{
				throw std::runtime_error("there is no Race Course in it");
			}

			auto out = std::make_unique<CourseDesign>();
			RaceCourse course;
			Read(*root, "Race Course", course);
			out->Name = course.Name;
			out->Region = course.Region;
			out->RouteName = course.RouteName;
			out->TunnelName = course.TunnelName;
			out->Start = course.Start;
			out->Photo = course.Photo;
			out->Theme.LanesPerSide = course.LanesPerSide;
			out->Theme.LaneWidth = course.LaneWidth;
			ReadLook(document.Settings, out->Theme, out->Relief);
			Spline road;
			const std::vector<glm::vec3> points = PointsOf(document, *root, &road);

			if (points.size() < 4)
			{
				throw std::runtime_error(root->Name + ": a course needs a Spline with 4 points or more");
			}

			for (std::size_t i = 0; i < points.size(); ++i)
			{
				const glm::vec3& p = points[i];
				const float radius = i < road.Radii.size() && road.Radii[i] > 0.0f ? road.Radii[i] : 100.0f;
				out->Corners.push_back({ { p.x, p.z }, p.y, radius, road.GetWidth(i), road.GetBank(i) });
			}

			CheckPlace(*root, out->Start, points.size(), "Start");
			std::vector<std::uint64_t> roads; // The entity of each, for the routes.
			std::vector<std::pair<const EntityRecord*, RaceRoute>> routes;

			for (const EntityRecord& entity : document.GetEntities())
			{
				if (!document.IsEnabled(entity.Id))
				{
					continue;
				}

				const auto here = [&]
				{
					return glm::vec3(Engine::GetWorldMatrix(document, entity)[3]);
				};
				RaceJump jump;
				RaceTunnel tunnel;
				RaceShortcut cut;
				RaceSideRoad side;
				RaceRoute route;
				RaceZone zone;
				RaceWater water;
				RaceHill hill;
				RaceLandmark mark;
				RaceSpot spot;

				if (Read(entity, "Road Jump", jump))
				{
					CheckPlace(entity, jump.At, points.size(), "At");
					out->Jumps.push_back(ToJump(jump));
				}

				if (Read(entity, "Tunnel", tunnel))
				{
					CheckPlace(entity, tunnel.From, points.size(), "From");
					CheckPlace(entity, tunnel.To, points.size(), "To");
					out->Tunnels.push_back({ tunnel.From, tunnel.To });
				}

				if (Read(entity, "Shortcut", cut))
				{
					CheckPlace(entity, cut.From, points.size(), "From");
					CheckPlace(entity, cut.To, points.size(), "To");
					out->Shortcuts.push_back({ cut.From, cut.To, Flat(PointsOf(document, entity)), cut.Covered, cut.HasJump ? cut.JumpAlong : -1.0f, cut.Style });
				}

				if (Read(entity, "Side Road", side))
				{
					CheckPlace(entity, side.From, points.size(), "From");
					CourseRoad made;
					made.From = side.From;
					made.To = side.Joins ? side.To : -1.0f;
					made.Radius = side.Radius;
					made.Via = Flat(PointsOf(document, entity));

					if (made.Via.empty() && !side.Joins)
					{
						throw std::runtime_error(entity.Name + ": a road that does not join the course again needs a Spline that says where it goes");
					}

					for (const std::uint64_t child : document.GetChildren(entity.Id))
					{
						SideRoadJump ramp;

						if (document.IsEnabled(child) && Read(*document.Find(child), "Side Road Jump", ramp))
						{
							made.Jumps.push_back(ToJump(ramp));
						}
					}

					out->Roads.push_back(std::move(made));
					roads.push_back(entity.Id);
				}

				if (Read(entity, "Race Route", route))
				{
					routes.push_back({ &entity, route });
				}

				if (Read(entity, "Roadside", zone))
				{
					out->Zones.push_back({ zone.From, zone.To, zone.Side == RoadSide::Left ? -1 : zone.Side == RoadSide::Right ? 1 : 0, zone.Kind });
				}

				if (Read(entity, "Course Water", water))
				{
					Spline line;
					CourseWater made;
					made.Points = PointsOf(document, entity, &line);
					made.Area = line.Closed;
					made.Wet = water.Wet;
					made.Width = line.Width > 0.0f ? line.Width : 30.0f;
					made.Bank = water.Bank;
					made.Depth = water.Depth;
					made.Waves = water.Waves;

					if (made.Points.size() < (made.Area ? 3u : 2u))
					{
						throw std::runtime_error(entity.Name + ": water needs a Spline with " + (made.Area ? "3" : "2") + " points or more");
					}

					out->Waters.push_back(std::move(made));
				}

				if (Read(entity, "Course Hill", hill))
				{
					const glm::vec3 at = here();
					out->Hills.push_back({ { at.x, at.z }, hill.Radius, hill.Height, hill.Steep });
				}

				if (Read(entity, "Landmark", mark))
				{
					CourseLandmark made;
					made.Kind = Landmarks[static_cast<std::size_t>(mark.Kind)].Name;
					const glm::vec3 at = here();
					made.At = { at.x, at.z };
					made.Yaw = YawOf(document, entity);
					made.Size = mark.Size;
					made.Speed = mark.Speed;

					if (entity.Find("Spline"))
					{
						made.Path = PointsOf(document, entity);
						made.At = glm::vec2(0.0f);
					}

					out->Landmarks.push_back(std::move(made));
				}

				if (Read(entity, "Race Spot", spot))
				{
					const glm::vec3 at = here();

					if (spot.Kind == SpotKind::Billboard)
					{
						out->Boards.push_back({ at.x, at.z });
					}
					else
					{
						out->Targets.push_back({ { at.x, at.z }, spot.Title });
					}
				}
			}

			if (routes.size() >= static_cast<std::size_t>(RoutesMax))
			{
				throw std::runtime_error("a course has " + std::to_string(RoutesMax - 1) + " Race Routes at most");
			}

			for (const auto& [entity, route] : routes)
			{
				CourseRoute made;
				made.Name = route.Title;

				for (const Engine::EntityRef& road : route.Roads)
				{
					const auto found = std::find(roads.begin(), roads.end(), road.Id);

					if (found == roads.end())
					{
						throw std::runtime_error(entity->Name + ": one of its roads is no Side Road of this scene");
					}

					made.Roads.push_back(static_cast<int>(found - roads.begin()));
				}

				if (made.Roads.empty())
				{
					throw std::runtime_error(entity->Name + ": a route needs a Side Road to take");
				}

				out->Routes.push_back(std::move(made));
			}

			FinishCourse(*out);
			return out;
		}
		catch (const std::exception& problem)
		{
			error = problem.what();
			return nullptr;
		}
	}

	SceneDocument WriteCourse(const CourseDesign& course)
	{
		SceneDocument document;
		document.Name = course.Name;
		const auto add = [&](std::string name, std::uint64_t parent, const glm::vec3& at = glm::vec3(0.0f), float yaw = 0.0f)
		{
			EntityRecord record;
			record.Id = document.NewId();
			record.Parent = parent;
			record.Name = std::move(name);
			Engine::Transform transform;
			transform.SetPosition(at);
			Put(record, "Transform", transform);
			Engine::SetField(record.Components.back().Fields, "Rotation", Engine::Value::MakeVec3(0.0f, yaw, 0.0f));
			return record;
		};
		// Only for the eye: the game looks up the height of what stands on the ground itself.
		const auto heightAt = [&](const glm::vec2& at)
		{
			const auto nearest = std::min_element(course.Corners.begin(), course.Corners.end(),
				[&](const CourseCorner& a, const CourseCorner& b) { return glm::distance(a.At, at) < glm::distance(b.At, at); });
			return nearest->Height;
		};
		const auto raised = [&](const std::vector<glm::vec2>& flat)
		{
			std::vector<glm::vec3> points;

			for (const glm::vec2& p : flat)
			{
				points.push_back({ p.x, heightAt(p), p.y });
			}

			return points;
		};
		const auto line = [](std::vector<glm::vec3> points, bool closed, float width, Engine::SplineShape shape, float radius = 0.0f)
		{
			Spline spline;
			spline.Shape = shape;
			spline.Closed = closed;
			spline.Width = width;
			spline.Radii.assign(radius > 0.0f ? points.size() : 0, radius);
			spline.Points = std::move(points);
			return spline;
		};
		const auto numbered = [](const char* name, std::size_t index)
		{
			return std::string(name) + " " + std::to_string(index + 1);
		};

		// The settings.
		const TrackTheme& theme = course.Theme;
		CourseLook look{ theme.Night, theme.Rain, theme.Snow, theme.SkyZenith, theme.SkyHorizon, theme.SunColor, theme.SunElevation, theme.SunAzimuth, theme.SunStrength,
			theme.Fill, theme.Fog, theme.FogDensity, theme.Ground, theme.Wall, theme.Accent, theme.Exposure, theme.Saturation, theme.Clouds, theme.Temperature };
		Put(document.Settings, "Course Look", look);
		Put(document.Settings, "Course Land", CourseLand{ theme.Kind, theme.Seed, course.Relief });
		Put(document.Settings, "Race Rules", RaceRules{});

		// The road.
		EntityRecord root = add("Course", 0);
		const std::uint64_t rootId = root.Id;
		Spline road;
		road.Shape = Engine::SplineShape::Corners;
		road.Closed = true;

		for (const CourseCorner& corner : course.Corners)
		{
			road.Points.push_back({ corner.At.x, corner.Height, corner.At.y });
			road.Radii.push_back(corner.Radius);
			road.Widths.push_back(corner.Width);
			road.Banks.push_back(corner.Bank);
		}

		road.Trim();
		Put(root, "Spline", road);
		Put(root, "Race Course", RaceCourse{ course.Name, course.Region, course.RouteName, theme.LanesPerSide, theme.LaneWidth, course.Start, course.Photo, course.TunnelName });
		document.Insert(std::move(root));

		for (const CourseJump& jump : course.Jumps)
		{
			EntityRecord record = add(jump.Name.empty() ? numbered("Jump", static_cast<std::size_t>(&jump - course.Jumps.data())) : jump.Name, rootId);
			Put(record, "Road Jump", FromJump<RaceJump>(jump));
			document.Insert(std::move(record));
		}

		for (std::size_t i = 0; i < course.Tunnels.size(); ++i)
		{
			EntityRecord record = add(numbered("Tunnel", i), rootId);
			Put(record, "Tunnel", RaceTunnel{ course.Tunnels[i].From, course.Tunnels[i].To });
			document.Insert(std::move(record));
		}

		for (std::size_t i = 0; i < course.Shortcuts.size(); ++i)
		{
			const CourseShortcut& cut = course.Shortcuts[i];
			EntityRecord record = add(numbered("Shortcut", i), rootId);
			Put(record, "Spline", line(raised(cut.Via), false, 0.0f, Engine::SplineShape::Smooth));
			Put(record, "Shortcut", RaceShortcut{ cut.From, cut.To, cut.Covered, cut.Style, cut.Jump >= 0.0f, cut.Jump >= 0.0f ? cut.Jump : 0.5f });
			document.Insert(std::move(record));
		}

		std::vector<std::uint64_t> roads;

		for (std::size_t i = 0; i < course.Roads.size(); ++i)
		{
			const CourseRoad& side = course.Roads[i];
			EntityRecord record = add(numbered("Side Road", i), rootId);
			const std::uint64_t id = record.Id;
			Put(record, "Spline", line(raised(side.Via), false, 0.0f, Engine::SplineShape::Corners, side.Radius));
			Put(record, "Side Road", RaceSideRoad{ side.From, side.To >= 0.0f, side.To >= 0.0f ? side.To : side.From + 1.0f, side.Radius });
			document.Insert(std::move(record));
			roads.push_back(id);

			for (std::size_t k = 0; k < side.Jumps.size(); ++k)
			{
				EntityRecord ramp = add(side.Jumps[k].Name.empty() ? numbered("Jump", k) : side.Jumps[k].Name, id);
				Put(ramp, "Side Road Jump", FromJump<SideRoadJump>(side.Jumps[k]));
				document.Insert(std::move(ramp));
			}
		}

		for (const CourseRoute& route : course.Routes)
		{
			EntityRecord record = add("Route: " + route.Name, rootId);
			RaceRoute made;
			made.Title = route.Name;

			for (const int number : route.Roads)
			{
				made.Roads.push_back({ roads.at(static_cast<std::size_t>(number)) });
			}

			Put(record, "Race Route", made);
			document.Insert(std::move(record));
		}

		const auto group = [&](const char* name, bool wanted) -> std::uint64_t
		{
			if (!wanted)
			{
				return 0;
			}

			EntityRecord record = add(name, 0);
			const std::uint64_t id = record.Id;
			document.Insert(std::move(record));
			return id;
		};

		for (std::size_t i = 0; i < course.Zones.size(); ++i)
		{
			const CourseZone& zone = course.Zones[i];
			EntityRecord record = add(numbered("Roadside", i), rootId);
			Put(record, "Roadside", RaceZone{ zone.From, zone.To, zone.Side < 0 ? RoadSide::Left : zone.Side > 0 ? RoadSide::Right : RoadSide::Both, zone.Kind });
			document.Insert(std::move(record));
		}

		const std::uint64_t land = group("Land", !course.Waters.empty() || !course.Hills.empty());

		for (std::size_t i = 0; i < course.Waters.size(); ++i)
		{
			const CourseWater& water = course.Waters[i];
			EntityRecord record = add(numbered(water.Waves > 0.0f ? "Sea" : !water.Wet ? "Gorge" : water.Area ? "Lake" : "River", i), land);
			Put(record, "Spline", line(water.Points, water.Area, water.Width, Engine::SplineShape::Corners));
			Put(record, "Course Water", RaceWater{ water.Wet, water.Bank, water.Depth, water.Waves });
			document.Insert(std::move(record));
		}

		for (std::size_t i = 0; i < course.Hills.size(); ++i)
		{
			const CourseHill& hill = course.Hills[i];
			EntityRecord record = add(numbered("Hill", i), land, { hill.At.x, heightAt(hill.At), hill.At.y });
			Put(record, "Course Hill", RaceHill{ hill.Radius, hill.Height, hill.Steep });
			document.Insert(std::move(record));
		}

		const std::uint64_t marks = group("Landmarks", !course.Landmarks.empty());

		for (const CourseLandmark& mark : course.Landmarks)
		{
			const auto kind = Find<LandmarkKind>(Landmarks, mark.Kind);
			const bool moves = !mark.Path.empty();
			EntityRecord record = add(Landmarks[static_cast<std::size_t>(kind)].Shown, marks, moves ? glm::vec3(0.0f) : glm::vec3(mark.At.x, heightAt(mark.At), mark.At.y), moves ? 0.0f : mark.Yaw);

			if (moves)
			{
				Put(record, "Spline", line(mark.Path, false, 0.0f, Engine::SplineShape::Corners));
			}

			Put(record, "Landmark", RaceLandmark{ kind, mark.Size, mark.Speed });
			document.Insert(std::move(record));
		}

		const std::uint64_t spots = group("Things to Find", !course.Boards.empty() || !course.Targets.empty());

		for (std::size_t i = 0; i < course.Boards.size(); ++i)
		{
			const glm::vec2 at = course.Boards[i];
			EntityRecord record = add(numbered("Billboard", i), spots, { at.x, heightAt(at), at.y });
			Put(record, "Race Spot", RaceSpot{});
			document.Insert(std::move(record));
		}

		for (const CourseTarget& target : course.Targets)
		{
			EntityRecord record = add(target.Name, spots, { target.At.x, heightAt(target.At), target.At.y });
			Put(record, "Race Spot", RaceSpot{ SpotKind::Takedown, target.Name });
			document.Insert(std::move(record));
		}

		return document;
	}

} // namespace TakedownRush
