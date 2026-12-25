#include "City/CityScene.h"

#include "City/ManCatArt.h"
#include "Play/ManCatGame.h"

#include "Engine/Components/Transform.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/Spawning.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <utility>

namespace ManCat
{

	using Engine::FieldFlags;

	namespace
	{

		constexpr const char* CityFile = "Scenes/PortFeline.swimscene";
		constexpr const char* CityName = "Port Feline";
		constexpr const char* FightName = "Fight";
		constexpr const char* PlaceName = "City Place";
		constexpr const char* StormName = "Storm";
		constexpr const char* MovesName = "Hero Moves";
		constexpr const char* RulesName = "Fight Rules";

		// It marks the scene as the city.
		struct Island
		{
			float Barrier = 420.0f;
		};

		struct Fight
		{
			float Radius = 14.0f;
			int Thugs = 6;
			int BatThugs = 2;
			int Ninjas = 0;
			std::string Ambience;
		};

		enum class PlaceKind : std::uint8_t
		{
			Chair,
			Start,
			Perch,
		};

		struct CityPlace
		{
			PlaceKind Kind = PlaceKind::Chair;
		};

		Level current;
		std::shared_ptr<const Engine::SceneDocument> currentScene;
		std::shared_ptr<const Engine::SceneDocument> played;

		bool IsChair(const Engine::TypeRegistry& types, const Engine::SceneDocument& document, const Engine::EntityRecord& record)
		{
			CityPlace place;
			return Engine::ReadComponent(types, record, PlaceName, &place) && place.Kind == PlaceKind::Chair && document.IsEnabled(record.Id);
		}

		bool SameSolids(const std::vector<Box>& a, const std::vector<Box>& b)
		{
			return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Box& x, const Box& y) { return x.Min == y.Min && x.Max == y.Max; });
		}

		// The fight an entity stands under.
		const Engine::EntityRecord* FightOf(const Engine::SceneDocument& document, const Engine::EntityRecord& record)
		{
			for (const Engine::EntityRecord* at = &record; at; at = at->Parent ? document.Find(at->Parent) : nullptr)
			{
				if (at->Find(FightName))
				{
					return at;
				}
			}

			return nullptr;
		}

	} // namespace

	void RegisterCityTypes(Engine::TypeRegistry& types)
	{
		const std::string category = "Man Cat";
		types.Component<Island>(CityName, { .Category = category, .Tooltip = "Makes this scene the city: Play starts the night here, with the storm over it. Whatever has a static box Rigidbody "
																		  "is solid for the cat, the thugs, the grapnel, the camera and the rain; keep those straight along the axes.",
			.Replaces = { "Game Scene", "Sky", "Look" } })
			.Field("Barrier", &Island::Barrier, { .Tooltip = "Metres from the middle: he cannot glide out further.", .Min = 100.0, .Max = 1000.0 });
		types.Component<Fight>(FightName, { .Category = category, .Tooltip = "A crowd to beat, round this entity. The entity's name is the fight's. The chairs they throw are the City Places of the kind Chair under it." })
			.Field("Radius", &Fight::Radius, { .Tooltip = "Metres.", .Min = 4.0, .Max = 40.0, .Step = 0.1 })
			.Field("Thugs", &Fight::Thugs, { .Tooltip = "They punch, hook and kick.", .Min = 0, .Max = 40 })
			.Field("BatThugs", &Fight::BatThugs, { .Label = "Thugs with bats", .Min = 0, .Max = 20 })
			.Field("Ninjas", &Fight::Ninjas, { .Tooltip = "They block what they see coming.", .Min = 0, .Max = 20 })
			.Field("Ambience", &Fight::Ambience, { .Tooltip = "A loop in Assets/Audio/ManCat, without its ending. It is heard as he comes near." });
		types.Component<CityPlace>(PlaceName, { .Category = category, .Tooltip = "What this entity's place means to the game." })
			.Field("Kind", &CityPlace::Kind, { .Tooltip = "Chair: the thugs of the Fight above it lift and throw it. Start: the night begins here, facing the way the entity does; without one it begins on a stone cat over the square. "
														 "Perch: a stone cat to sit on, facing the way the entity does.",
											   .Choices = { "Chair", "Start", "Perch" } });
		types.Setting<StormSettings>(StormName, { .Category = category, .Tooltip = "The weather and the light over the city.", .OnlyWith = CityName })
			.Field("Rain", &StormSettings::Rain, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Puddles", &StormSettings::Puddles, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Wind", &StormSettings::Wind, { .Tooltip = "Metres a second.", .Min = 0.0, .Max = 20.0, .Flags = FieldFlags::Slider })
			.Field("WindFrom", &StormSettings::WindFrom, { .Tooltip = "The way it blows.", .Flags = FieldFlags::Radians })
			.Field("Fog", &StormSettings::Fog, { .Min = 0.0, .Max = 0.05, .Step = 0.0001, .Flags = FieldFlags::Slider })
			.Field("Exposure", &StormSettings::Exposure, { .Tooltip = "Stops, over what the eye gets used to.", .Min = -4.0, .Max = 4.0, .Flags = FieldFlags::Slider })
			.Field("Moon", &StormSettings::Moon, { .Tooltip = "Its light from behind the clouds.", .Min = 0.0, .Max = 20.0, .Step = 0.05 })
			.Field("LightningFrom", &StormSettings::LightningFrom, { .Tooltip = "Seconds between two bolts, at least.", .Min = 0.5, .Step = 0.1 })
			.Field("LightningTo", &StormSettings::LightningTo, { .Tooltip = "And at most.", .Min = 0.5, .Step = 0.1 })
			.Field("SeaWind", &StormSettings::SeaWind, { .Tooltip = "The wind that made the waves. From 11 m/s the crests come through the streets.", .Min = 0.0, .Max = 20.0, .Step = 0.05 });
		types.Setting<HeroMoves>(MovesName, { .Category = category, .Tooltip = "How the cat moves, in metres and seconds.", .OnlyWith = CityName })
			.Field("JogSpeed", &HeroMoves::JogSpeed, { .Min = 1.0, .Max = 20.0, .Step = 0.05 })
			.Field("SprintSpeed", &HeroMoves::SprintSpeed, { .Min = 2.0, .Max = 40.0, .Step = 0.05 })
			.Field("JumpSpeed", &HeroMoves::JumpSpeed, { .Min = 1.0, .Max = 30.0, .Step = 0.05 })
			.Field("Gravity", &HeroMoves::Gravity, { .Min = 2.0, .Max = 60.0, .Step = 0.1 })
			.Field("ReelSpeed", &HeroMoves::ReelSpeed, { .Tooltip = "Of the grapnel.", .Min = 5.0, .Max = 80.0, .Step = 0.1 })
			.Field("GlideSpeed", &HeroMoves::GlideSpeed, { .Tooltip = "Gliding straight on.", .Min = 5.0, .Max = 40.0, .Step = 0.1 })
			.Field("DiveTopSpeed", &HeroMoves::DiveTopSpeed, { .Min = 10.0, .Max = 90.0, .Step = 0.1 });
		types.Setting<FightRules>(RulesName, { .Category = category, .Tooltip = "How hard the fights are.", .OnlyWith = CityName })
			.Field("Lives", &FightRules::Lives, { .Min = 1, .Max = 99 })
			.Field("Health", &FightRules::Health, { .Min = 1.0 })
			.Field("HealthBack", &FightRules::HealthBack, { .Tooltip = "A second, away from fights.", .Min = 0.0, .Step = 0.1 })
			.Field("ThugHealth", &FightRules::ThugHealth, { .Tooltip = "In plain blows.", .Min = 1.0, .Step = 0.1 })
			.Field("BatThugHealth", &FightRules::BatThugHealth, { .Min = 1.0, .Step = 0.1 })
			.Field("NinjaHealth", &FightRules::NinjaHealth, { .Min = 1.0, .Step = 0.1 })
			.Field("ThugWindup", &FightRules::ThugWindup, { .Tooltip = "Seconds between showing an attack and landing it: the time to counter.", .Min = 0.1, .Max = 3.0, .Step = 0.01 })
			.Field("BatThugWindup", &FightRules::BatThugWindup, { .Min = 0.1, .Max = 3.0, .Step = 0.01 })
			.Field("NinjaWindup", &FightRules::NinjaWindup, { .Min = 0.1, .Max = 3.0, .Step = 0.01 })
			.Field("ThugDamage", &FightRules::ThugDamage, { .Min = 0.0 })
			.Field("BatThugDamage", &FightRules::BatThugDamage, { .Min = 0.0 })
			.Field("NinjaDamage", &FightRules::NinjaDamage, { .Min = 0.0 })
			.Field("ChairDamage", &FightRules::ChairDamage, { .Tooltip = "Of a thrown chair.", .Min = 0.0 })
			.Field("TakedownCost", &FightRules::TakedownCost, { .Tooltip = "Hits of a combo it takes to charge.", .Min = 1, .Max = 50 })
			.Field("CaterangStormCost", &FightRules::CaterangStormCost, { .Min = 1, .Max = 50 })
			.Field("WhirlCost", &FightRules::WhirlCost, { .Min = 1, .Max = 50 })
			.Field("NineLivesCost", &FightRules::NineLivesCost, { .Min = 1, .Max = 50 })
			.Field("GelCharges", &FightRules::GelCharges, { .Tooltip = "Of explosive gel, out at once.", .Min = 1, .Max = 12 });
	}

	// --- The level --------------------------------------------------------------------

	bool HasCity(const Engine::SceneDocument& document)
	{
		return std::any_of(document.GetEntities().begin(), document.GetEntities().end(),
			[&document](const Engine::EntityRecord& record)
			{
				return record.Find(CityName) && document.IsEnabled(record.Id);
			});
	}

	bool IsCityRecord(const Engine::EntityRecord& record)
	{
		return Engine::IsSceneryRecord(record) || record.Find("Rigidbody");
	}

	Level ReadLevel(const Engine::TypeRegistry& types, const Engine::SceneDocument& document)
	{
		Level level;
		Engine::ReadComponent(types, document.Settings, StormName, &level.Storm);
		Engine::ReadComponent(types, document.Settings, MovesName, &level.Moves);
		Engine::ReadComponent(types, document.Settings, RulesName, &level.Rules);
		std::vector<std::uint64_t> owners;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (!document.IsEnabled(record.Id))
			{
				continue;
			}

			Island island;

			if (Engine::ReadComponent(types, record, CityName, &island))
			{
				level.Barrier = island.Barrier;
			}

			Fight fight;

			if (Engine::ReadComponent(types, record, FightName, &fight))
			{
				Arena arena;
				arena.Name = record.Name;
				arena.Centre = glm::vec3(Engine::GetWorldMatrix(document, record)[3]);
				arena.Radius = fight.Radius;
				arena.Thugs = fight.Thugs;
				arena.BatThugs = fight.BatThugs;
				arena.Ninjas = fight.Ninjas;
				arena.Ambience = fight.Ambience;
				level.Arenas.push_back(std::move(arena));
				owners.push_back(record.Id);
			}

			CityPlace place;
			const bool isPlace = Engine::ReadComponent(types, record, PlaceName, &place);

			if (isPlace && place.Kind == PlaceKind::Start && !level.Start)
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				level.Start = Perch{ glm::vec3(world[3]), std::atan2(world[2].x, world[2].z) };
			}

			if (isPlace && place.Kind == PlaceKind::Perch)
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				level.Perches.push_back({ glm::vec3(world[3]), std::atan2(world[2].x, world[2].z) });
			}

			Engine::Rigidbody body;

			if (Engine::ReadComponent(types, record, "Rigidbody", &body) && body.type == Engine::RigidbodyType::Static && body.collider.type == Engine::ColliderType::Box && !body.isTrigger)
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				const glm::vec3 size = body.collider.box.halfExtents;
				const glm::vec3 half = size.x * glm::abs(glm::vec3(world[0])) + size.y * glm::abs(glm::vec3(world[1])) + size.z * glm::abs(glm::vec3(world[2]));
				level.Solids.push_back({ glm::vec3(world[3]) - half, glm::vec3(world[3]) + half });
			}
		}

		// The chairs last: a parent need not come before its children.
		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			const Engine::EntityRecord* owner = IsChair(types, document, record) ? FightOf(document, record) : nullptr;

			if (const auto found = std::find(owners.begin(), owners.end(), owner ? owner->Id : 0); found != owners.end())
			{
				level.Arenas[std::size_t(found - owners.begin())].Chairs.push_back(glm::vec3(Engine::GetWorldMatrix(document, record)[3]));
			}
		}

		return level;
	}

	void LoadLevel(Engine::Scene& scene)
	{
		const auto* types = scene.GetServices().Types;
		const auto& files = scene.GetProjectFiles();
		current = {};
		currentScene = played;

		if (!currentScene && files)
		{
			std::string error;

			if (auto read = files->ReadScene(CityFile, &error))
			{
				currentScene = std::make_shared<const Engine::SceneDocument>(std::move(*read));
			}
			else
			{
				std::cerr << "[ManCat] " << CityFile << ": " << error << '\n';
			}
		}

		if (types && currentScene)
		{
			current = ReadLevel(*types, *currentScene);
		}
	}

	const Level& GetLevel() { return current; }

	std::shared_ptr<const Engine::SceneDocument> GetLevelScene() { return currentScene; }

	void SetPlayedCity(std::shared_ptr<const Engine::SceneDocument> document) { played = std::move(document); }

	int GetSpecialCost(int which)
	{
		const FightRules& rules = GetLevel().Rules;

		switch (which)
		{
		case 1: return rules.TakedownCost;
		case 2: return rules.CaterangStormCost;
		case 3: return rules.WhirlCost;
		case 4: return rules.NineLivesCost;
		default: return 99;
		}
	}

	std::shared_ptr<const CityData> MakeLevelCity(const Level& level)
	{
		auto city = std::make_shared<CityData>();
		city->Solids = level.Solids;
		city->Arenas = level.Arenas;
		city->Perches = level.Perches;
		city->Barrier = level.Barrier;
		// The hero's perch on the title screen: a stone cat high over the square.
		city->MenuPerch = level.Perches.empty() ? Perch{ glm::vec3(0.0f, 46.0f, -18.0f), 0.0f } : level.Perches.front();
		float best = -1.0e9f;

		for (const Perch& perch : level.Perches)
		{
			const float distance = glm::length(glm::vec2(perch.Position.x, perch.Position.z - 10.0f));
			const float score = perch.Position.y * 1.5f - distance;

			if (distance < 90.0f && perch.Position.y < 70.0f && score > best)
			{
				best = score;
				city->MenuPerch = perch;
			}
		}

		city->Start = level.Start.value_or(city->MenuPerch);
		FindRoofs(*city);
		return city;
	}

	std::shared_ptr<const CityData> PrepareCity() { return MakeLevelCity(GetLevel()); }

	// --- Edited -----------------------------------------------------------------------

	void CityPreview::TakeAway(std::vector<entt::entity>& entities)
	{
		for (const entt::entity entity : entities)
		{
			if (scene.GetRegistry().valid(entity))
			{
				scene.DestroyEntity(entity);
			}
		}

		entities.clear();
	}

	void CityPreview::Read(const Engine::SceneDocument& document)
	{
		problems.clear();
		const auto* types = scene.GetServices().Types;

		if (!types || !HasCity(document))
		{
			wanted.reset();
			return;
		}

		Level level = ReadLevel(*types, document);

		if (entered && (!wanted || !(wanted->Storm == level.Storm)))
		{
			night.SetStorm(scene, level.Storm);
		}

		// The rain is kept off the roofs there are.
		if (!city || !SameSolids(city->Solids, level.Solids))
		{
			city = MakeLevelCity(level);

			if (std::exchange(entered, false))
			{
				night.Leave(scene);
				look.Leave(scene);
			}
		}

		wanted = std::move(level);
		fightsChanged = true;

		for (const Arena& arena : wanted->Arenas)
		{
			if (arena.Thugs + arena.BatThugs + arena.Ninjas == 0)
			{
				problems.push_back(arena.Name + ": a Fight with nobody in it is won before it begins.");
			}
		}

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (IsChair(*types, document, record) && !FightOf(document, record))
			{
				problems.push_back(record.Name + ": a chair belongs under an entity with a Fight, else nobody throws it.");
			}
		}
	}

	void CityPreview::ShowFights()
	{
		TakeAway(fights);
		fightsChanged = false;
		auto& render = *scene.GetRenderServices();
		const Engine::MeshRendererPart* chair = GetProp(scene, "Chair");
		const auto ring = GetMaterial(scene, "Props/FightRing");

		if (!chair)
		{
			fightsChanged = true; // Again when it is read.
			return;
		}

		for (const Arena& arena : wanted->Arenas)
		{
			// Dashes round its edge, on whatever ground is there.
			const int dashes = std::max(12, int(arena.Radius * 2.5f));

			for (int i = 0; i < dashes; ++i)
			{
				const float angle = float(i) / float(dashes) * 6.2831853f;
				glm::vec3 at = arena.Centre + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * arena.Radius;
				at.y = GroundAt(*city, at.x, at.z, arena.Centre.y + 1.0f);
				Engine::MeshSpawn dash;
				dash.Name = "Fight ring";
				dash.Mesh = render.Meshes->Get(Engine::BuiltinMesh::Cube);
				dash.Material = ring;
				dash.Position = at + glm::vec3(0.0f, 0.04f, 0.0f);
				dash.Rotation = glm::angleAxis(-angle, glm::vec3(0.0f, 1.0f, 0.0f));
				dash.Scale = glm::vec3(0.09f, 0.04f, arena.Radius * 6.2831853f / float(dashes) * 0.5f);
				dash.Flags = Swim::Render::RenderObjectFlags::Visible;
				fights.push_back(Engine::SpawnMesh(scene, dash));
			}

			for (const glm::vec3& at : arena.Chairs)
			{
				Engine::MeshSpawn spawn;
				spawn.Name = "Chair";
				spawn.Mesh = chair->Mesh;
				spawn.Material = chair->MaterialSet;
				spawn.Position = at;
				spawn.Rotation = glm::angleAxis(float(fights.size()) * 1.3f, glm::vec3(0.0f, 1.0f, 0.0f));
				fights.push_back(Engine::SpawnMesh(scene, spawn));
			}
		}
	}

	void CityPreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		if (revision != readRevision)
		{
			readRevision = revision;
			Read(document);
		}

		if (!wanted)
		{
			Leave();
			return;
		}

		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		const bool first = !entered;

		if (first)
		{
			entered = true;
			look.Enter(scene);
		}

		const Engine::GameGraphics::FrameScope graphics(scene);

		if (first)
		{
			night.Enter(scene, *city, wanted->Storm, true);
		}

		if (fightsChanged)
		{
			ShowFights();
		}

		const auto* cameras = scene.GetCameraSystem();
		night.Update(scene, static_cast<float>(GetMotion(dt)), cameras ? cameras->GetCamera().GetPosition() : glm::vec3(0.0f));
	}

	void CityPreview::Leave()
	{
		TakeAway(fights);
		city.reset();

		if (entered)
		{
			night.Leave(scene);
			look.Leave(scene);
			entered = false;

			if (auto* content = scene.GetContent())
			{
				content->SetSkyPicture({});
			}
		}
	}

	std::optional<float> CityPreview::GetGround(float x, float z) const
	{
		return city ? std::optional(GroundAt(*city, x, z, 1000.0f)) : std::nullopt;
	}

	// --- Played -----------------------------------------------------------------------

	void CityPlay::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		if (started || !HasCity(document))
		{
			return;
		}

		started = true;
		SetPlayedCity(std::make_shared<const Engine::SceneDocument>(document));
		LoadLevel(scene);
		Session& session = GetSession();
		session.Autopilot = false;
		session.StartArena = -1;
		session.NextScene = "ManCat";
		StartContent(scene, GetLevelScene().get());
		Engine::LoadingScreen::CoverAtOnce();
		// Straight in when the city is there from editing it, else past the reel.
		scene.DispatchCommand(UpdateContent(scene) ? "load ManCat Man Cat" : "load ManCatLoading");
	}

} // namespace ManCat
