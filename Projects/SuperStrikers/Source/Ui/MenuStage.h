#pragma once

#include "Art/Cast.h"
#include "StrikersGraphics.h"

#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"

#include <glm/glm.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

// What stands behind the menus and the results is Scenes/Menu.swimscene: the street, its lamps, where
// the captains stand and where the camera is. Edited and played it is the same scene.
namespace SuperStrikers
{

	enum class MenuSpot : unsigned char
	{
		Alone,
		Left, // Of two who face each other.
		Right,
	};

	enum class MenuShot : unsigned char
	{
		Title,	// One captain, right of the menu's list.
		Pick,	// One, in the middle.
		Versus, // Two, facing us from both sides.
		Quiet,	// Far off and out of the way of a page full of text.
		Winner, // One, low and close, right.
	};

	inline constexpr std::size_t MenuSpotCount = 3;
	inline constexpr std::size_t MenuShotCount = 5;

	// Somebody stands here, looking along the entity's -Z.
	struct MenuCaptain
	{
		MenuSpot Spot = MenuSpot::Alone;
		int Club = 0;
		bool Preview = true;
	};

	// Beside a light: it takes a colour of whoever is on show.
	struct MenuLamp
	{
		bool Second = false; // Of two on show; with one alone its other colour.
		bool Accent = false;
	};

	// Beside a camera: the menu's view for some of its pages.
	struct MenuView
	{
		MenuShot Shot = MenuShot::Title;
	};

	// Read from the scene. What is not in it stays as it is here.
	struct MenuStage
	{
		struct Place
		{
			glm::vec3 Position{ 0.0f };
			float Heading = 1.5707963f; // As ShowFigure has it: at the camera.
		};

		struct View
		{
			glm::vec3 Eye{ 0.0f, 1.45f, 5.6f };
			glm::vec3 Target{ 0.0f, 1.15f, 0.0f };
			float FieldOfView = 36.0f;
		};

		std::array<Place, MenuSpotCount> Places;
		std::array<View, MenuShotCount> Views;
	};

	void RegisterMenuTypes(Engine::TypeRegistry& types);

	bool IsMenuStage(const Engine::SceneDocument& document);

	MenuStage ReadMenuStage(const Engine::SceneDocument& document);

	// The scene as last played from the editor (it may not be saved), else the project's file. May be null.
	std::shared_ptr<const Engine::SceneDocument> ReadMenuScene();

	void ForgetMenuScene();

	// Its light and look, for a scene that is code.
	void ApplyMenuLook(Engine::Scene& scene, const Engine::SceneDocument& document);

	// Edited: the captains stand in it.
	class MenuPreview : public Engine::SceneBuilder
	{

	  public:

		explicit MenuPreview(const Engine::TypeContext& context) : scene(context.Target), content(context.Content) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::string GetStatus() const override;

	  private:

		struct Shown
		{
			MenuCaptain Who;
			MenuStage::Place Where;
			bool There = false;
		};

		Engine::Scene& scene;
		Engine::SceneContent* content;
		Engine::GameGraphics::Look look{ GraphicsSettings() };
		std::array<ShowFigure, MenuSpotCount> figures;
		std::array<Shown, MenuSpotCount> shown;
		std::uint64_t readRevision = ~0ull;
		std::uint64_t clubs = 0;
		std::chrono::steady_clock::time_point filesRead;
		int waiting = -1; // The club being read.
		bool entered = false;

	};

	// Played: the menu takes over, with the scene as it is now.
	class MenuPlay : public Engine::SceneBuilder
	{

	  public:

		explicit MenuPlay(const Engine::TypeContext&) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		bool kept = false;

	};

} // namespace SuperStrikers
