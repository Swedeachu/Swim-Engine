#include "City/TitleScene.h"

#include "Cast/ManCatMoves.h"
#include "City/CityScene.h"
#include "City/ManCatArt.h"

#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <utility>

namespace ManCat
{

	namespace
	{

		constexpr const char* TitleFile = "Scenes/Title.swimscene";
		constexpr const char* CityFile = "Scenes/PortFeline.swimscene";
		constexpr const char* PlaceName = "Title Place";

		struct TitleMark
		{
			TitlePlace Place = TitlePlace::Roof;
		};

		std::shared_ptr<const Engine::SceneDocument> played;

		bool HasAny(const TitlePlaces& places)
		{
			return std::any_of(places.begin(), places.end(), [](const auto& place) { return place.has_value(); });
		}

	} // namespace

	void RegisterTitleTypes(Engine::TypeRegistry& types)
	{
		types.Component<TitleMark>(PlaceName, { .Category = "Man Cat", .Tooltip = "Where moments of the title screen happen in the city: his feet, facing the way the entity does." })
			.Field("Place", &TitleMark::Place, { .Tooltip = "Roof: on watch, the first one. Street: in a brawl. Wall: hanging on the grapnel line. Sky: gliding. Hook: where the line of Wall is caught.",
												   .Choices = { "Roof", "Street", "Wall", "Sky", "Hook" } });
	}

	TitlePlaces ReadTitlePlaces(const Engine::TypeRegistry& types, const Engine::SceneDocument& document)
	{
		TitlePlaces places;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (TitleMark mark; document.IsEnabled(record.Id) && Engine::ReadComponent(types, record, PlaceName, &mark))
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				places[static_cast<std::size_t>(mark.Place)] = Perch{ glm::vec3(world[3]), std::atan2(world[2].x, world[2].z) };
			}
		}

		return places;
	}

	TitlePlaces GetTitlePlaces(Engine::Scene& scene)
	{
		const auto* types = scene.GetServices().Types;

		if (types && played)
		{
			return ReadTitlePlaces(*types, *played);
		}

		std::string error;
		const auto files = scene.GetProjectFiles();
		const auto read = types && files ? files->ReadScene(TitleFile, &error) : std::nullopt;

		if (!read && !error.empty())
		{
			std::cerr << "[ManCat] " << TitleFile << ": " << error << '\n';
		}

		return read ? ReadTitlePlaces(*types, *read) : TitlePlaces{};
	}

	void SetPlayedTitle(std::shared_ptr<const Engine::SceneDocument> document) { played = std::move(document); }

	// --- Edited -----------------------------------------------------------------------

	void TitlePreview::Enter()
	{
		std::string error;
		const auto* types = scene.GetServices().Types;
		const auto files = scene.GetContent() ? scene.GetContent()->GetFiles() : nullptr;
		const auto city = types && files ? files->ReadScene(CityFile, &error) : std::nullopt;

		if (!city)
		{
			failed = true;
			problems = { std::string(CityFile) + ": " + error };
			return;
		}

		entered = true;
		PrepareMoves(files);
		const Level level = ReadLevel(*types, *city);
		storm = level.Storm;
		look.Enter(scene);
		const Engine::GameGraphics::FrameScope graphics(scene);
		night.Enter(scene, *MakeLevelCity(level), storm, true);
		props.Start(scene, *types, files, *city, IsCityRecord);
	}

	void TitlePreview::ShowHero(const Perch& at)
	{
		const JointMatrices joints = ComputeJoints(PerchPose(0.0f));
		Palette palette;
		ComputePalette(joints, palette);
		TakeHeroAway();

		for (const char* part : { "Body", "Fur", "Eyes" })
		{
			const auto* art = GetSkin(scene, GetModelName(Look::Hero), part);

			if (!art)
			{
				TakeHeroAway(); // Again when it is read.
				return;
			}

			const entt::entity entity = scene.CreateEntity(std::string("Man Cat ") + part);
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(at.Position, glm::vec3(1.0f), glm::angleAxis(at.Yaw, glm::vec3(0.0f, 1.0f, 0.0f))));
			Engine::SkinnedMeshRenderer skin;
			skin.Mesh = art->Mesh;
			skin.MaterialSet = art->MaterialSet;
			skin.Palette = palette;
			skin.PoseRevision = 1;
			scene.AddComponent<Engine::SkinnedMeshRenderer>(entity, std::move(skin));
			hero.push_back(entity);
		}
	}

	void TitlePreview::TakeHeroAway()
	{
		for (const entt::entity entity : hero)
		{
			if (scene.GetRegistry().valid(entity))
			{
				scene.DestroyEntity(entity);
			}
		}

		hero.clear();
	}

	void TitlePreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		const auto* types = scene.GetServices().Types;
		const auto* render = scene.GetRenderServices();

		if (!types || !render || !render->HasRenderer())
		{
			return;
		}

		if (revision != readRevision)
		{
			readRevision = revision;
			places = ReadTitlePlaces(*types, document);
			TakeHeroAway();
		}

		if (!HasAny(places))
		{
			Leave();
			return;
		}

		if (!entered && !failed)
		{
			Enter();
		}

		if (!entered)
		{
			return;
		}

		const Engine::GameGraphics::FrameScope graphics(scene);
		props.Update();

		if (UpdateMoves())
		{
			TakeHeroAway(); // His pose may be another.
		}

		if (const auto& roof = places[static_cast<std::size_t>(TitlePlace::Roof)]; roof && hero.empty())
		{
			ShowHero(*roof);
		}

		const auto* cameras = scene.GetCameraSystem();
		night.Update(scene, static_cast<float>(GetMotion(dt)), cameras ? cameras->GetCamera().GetPosition() : glm::vec3(0.0f));
	}

	void TitlePreview::Leave()
	{
		TakeHeroAway();
		props.Stop();
		problems.clear();
		failed = false;

		if (std::exchange(entered, false))
		{
			night.Leave(scene);
			look.Leave(scene);

			if (auto* content = scene.GetContent())
			{
				content->SetSkyPicture({});
			}
		}
	}

	std::string TitlePreview::GetStatus() const { return entered && !props.IsReady() ? "Reading the city" : ""; }

	// --- Played -----------------------------------------------------------------------

	void TitlePlay::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		const auto* types = scene.GetServices().Types;

		if (!kept && types && HasAny(ReadTitlePlaces(*types, document)))
		{
			SetPlayedTitle(std::make_shared<const Engine::SceneDocument>(document));
		}

		kept = true;
	}

} // namespace ManCat
