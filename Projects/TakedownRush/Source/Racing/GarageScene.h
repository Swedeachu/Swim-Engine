#pragma once

#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Racing/ShowCar.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <memory>
#include <string>

// The garage of the menu's car page is Scenes/Menu.swimscene: its room and lamps, where the car
// stands and where the camera is. Edited and played it is the same scene.
namespace Engine
{
	class SceneDocument;
}

namespace TakedownRush
{

	inline constexpr float GarageSpin = 0.45f; // Radians a second.

	// The car on show stands on this entity, its nose along -Z.
	struct GarageCar
	{
		int Car = 0;
		int Paint = 0;
		bool Preview = true;
	};

	// Beside a camera: the car page's view.
	struct GarageView
	{
		float Sway = 0.2f;
	};

	// What is not in the scene stays as it is here.
	struct GarageStage
	{
		glm::vec3 CarAt{ 0.6f, 0.12f, 0.0f };
		glm::quat CarTurn{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 Eye{ -3.2f, 2.0f, 9.5f };
		glm::vec3 Target{ -1.35f, 0.95f, 0.0f };
		float FieldOfView = 40.0f;
		float Sway = 0.2f;
	};

	void RegisterGarageTypes(Engine::TypeRegistry& types);

	bool IsGarage(const Engine::SceneDocument& document);

	GarageStage ReadGarage(const Engine::SceneDocument& document);

	// The scene as last played from the editor (it may not be saved), else the project's file. May be null.
	std::shared_ptr<const Engine::SceneDocument> GetGarageScene();

	// Edited: a car stands in it.
	class GaragePreview : public Engine::SceneBuilder
	{

	  public:

		explicit GaragePreview(const Engine::TypeContext& context);

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::string GetStatus() const override;

	  private:

		void Read(const Engine::SceneDocument& document);

		Engine::Scene& scene;
		Engine::GameGraphics::Look look;
		ShowCar car;
		GarageStage stage;
		GarageCar wanted;
		GarageCar shown;
		std::uint64_t readRevision = ~0ull;
		float spin = 0.0f;
		bool there = false; // A garage, with a car to be seen.
		bool entered = false;
		bool waiting = false;

	};

	// Played: the menu takes over, with the scene as it is now.
	class GaragePlay : public Engine::SceneBuilder
	{

	  public:

		explicit GaragePlay(const Engine::TypeContext& context);

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		bool kept = false;

	};

} // namespace TakedownRush
