#include "Racing/GarageScene.h"

#include "Engine/Components/CameraComponent.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceTypes.h"
#include "Racing/RacingContent.h"

#include <algorithm>
#include <iostream>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		constexpr const char* SceneFile = "Scenes/Menu.swimscene";
		constexpr const char* CarName = "Garage Car";
		constexpr const char* ViewName = "Garage View";

		const Engine::TypeRegistry& Types()
		{
			struct Known : Engine::TypeRegistry
			{
				Known()
				{
					Engine::RegisterEngineTypes(*this);
					RegisterGarageTypes(*this);
				}
			};

			static const Known types;
			return types;
		}

		std::shared_ptr<const Engine::SceneDocument>& Played()
		{
			static std::shared_ptr<const Engine::SceneDocument> document;
			return document;
		}

		// The Sky and Look of the scene, over what the game's graphics settings did to them.
		void ApplyLook(Engine::Scene& scene, const Engine::SceneDocument& document)
		{
			for (const char* name : { "Sky", "Look" })
			{
				const Engine::TypeDesc* type = Types().Find(name);

				if (const auto* found = document.Settings.Find(name); found && type && type->Apply)
				{
					const std::shared_ptr<void> value = type->Make();
					type->Write(value.get(), found->Fields);
					type->Apply({ scene, scene.GetContent(), true, SceneFile }, value.get());
				}
			}
		}

	} // namespace

	void RegisterGarageTypes(Engine::TypeRegistry& types)
	{
		types.Component<GarageCar>(CarName, { .Category = "Race", .Tooltip = "Where the car stands on the menu's car page, its nose along -Z." })
			.Field("Car", &GarageCar::Car, { .Tooltip = "Shown here while editing: the number of a file in Assets/Cars. The game shows the one that is picked.", .Min = 0, .Max = CarTypeCount - 1 })
			.Field("Paint", &GarageCar::Paint, { .Tooltip = "And of one in Assets/Paints.", .Min = 0, .Max = PaintCount - 1 })
			.Field("Preview", &GarageCar::Preview, { .Tooltip = "Shown while editing." });
		types.Component<GarageView>(ViewName, { .Category = "Race", .Tooltip = "The camera beside it is the view of the menu's car page." })
			.Field("Sway", &GarageView::Sway, { .Tooltip = "How far it drifts from side to side, in metres.", .Min = 0.0, .Max = 2.0 });
	}

	bool IsGarage(const Engine::SceneDocument& document)
	{
		return std::any_of(document.GetEntities().begin(), document.GetEntities().end(), [](const Engine::EntityRecord& record) { return record.Find(CarName) || record.Find(ViewName); });
	}

	GarageStage ReadGarage(const Engine::SceneDocument& document)
	{
		GarageStage stage;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (!document.IsEnabled(record.Id))
			{
				continue;
			}

			GarageCar car;
			GarageView view;
			Engine::CameraComponent camera;

			if (Engine::ReadComponent(Types(), record, CarName, &car))
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				stage.CarAt = glm::vec3(world[3]);
				stage.CarTurn = glm::normalize(glm::quat_cast(glm::mat3(glm::normalize(glm::vec3(world[0])), glm::normalize(glm::vec3(world[1])), glm::normalize(glm::vec3(world[2])))));
			}

			if (Engine::ReadComponent(Types(), record, ViewName, &view) && Engine::ReadComponent(Types(), record, "Camera", &camera))
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				stage.Eye = glm::vec3(world[3]);
				stage.Target = stage.Eye - glm::normalize(glm::vec3(world[2])) * 9.7f; // About as far off as the car.
				stage.FieldOfView = camera.FieldOfView;
				stage.Sway = view.Sway;
			}
		}

		return stage;
	}

	std::shared_ptr<const Engine::SceneDocument> GetGarageScene()
	{
		if (Played())
		{
			return Played();
		}

		std::string error;
		const auto files = GetRaceFiles();

		if (auto read = files ? files->ReadScene(SceneFile, &error) : std::nullopt)
		{
			return std::make_shared<const Engine::SceneDocument>(std::move(*read));
		}

		if (files)
		{
			std::cerr << "[Racing] " << SceneFile << ": " << error << '\n';
		}

		return nullptr;
	}

	// --- Edited -----------------------------------------------------------------------

	GaragePreview::GaragePreview(const Engine::TypeContext& context) : scene(context.Target), look(GraphicsSettings()) {}

	void GaragePreview::Read(const Engine::SceneDocument& document)
	{
		there = false;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (GarageCar found; document.IsEnabled(record.Id) && Engine::ReadComponent(Types(), record, CarName, &found) && found.Preview)
			{
				there = true;
				wanted = found;
				wanted.Car = std::clamp(wanted.Car, 0, CarTypeCount - 1);
				wanted.Paint = std::clamp(wanted.Paint, 0, PaintCount - 1);
			}
		}

		stage = ReadGarage(document);
	}

	void GaragePreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer() || !scene.GetContent() || !scene.GetContent()->GetFiles())
		{
			return;
		}

		if (!IsGarage(document))
		{
			Leave();
			return;
		}

		if (!entered)
		{
			entered = true;
			look.Enter(scene);
			ApplyLook(scene, document);
		}

		const Engine::GameGraphics::FrameScope graphics(scene, true);

		if (revision != readRevision)
		{
			readRevision = revision;
			Read(document);
		}

		if (!there)
		{
			waiting = false;
			car.Destroy(scene);
			return;
		}

		VehicleContent::Start(scene);
		waiting = !VehicleContent::Update(scene);

		if (waiting)
		{
			return;
		}

		if (!car.Valid() || shown.Car != wanted.Car || shown.Paint != wanted.Paint)
		{
			CarLook paint;
			paint.Paint = wanted.Paint;
			car.SetMirrors(true);
			car.Spawn(scene, GetCarType(wanted.Car).Style, paint);
			shown = wanted;
		}

		spin += static_cast<float>(GetMotion(dt)) * GarageSpin;
		car.Place(scene, stage.CarAt, stage.CarTurn * glm::angleAxis(spin, glm::vec3(0, 1, 0)));
	}

	void GaragePreview::Leave()
	{
		car.Destroy(scene);
		readRevision = ~0ull;
		waiting = false;

		if (entered)
		{
			look.Leave(scene);
			entered = false;
		}
	}

	std::string GaragePreview::GetStatus() const { return waiting ? "Reading the cars" : ""; }

	// --- Played -----------------------------------------------------------------------

	GaragePlay::GaragePlay(const Engine::TypeContext&) {}

	void GaragePlay::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		if (!kept && IsGarage(document))
		{
			Played() = std::make_shared<const Engine::SceneDocument>(document);
		}

		kept = true;
	}

} // namespace TakedownRush
