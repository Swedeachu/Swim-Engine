#pragma once

#include "Art/Cast.h"
#include "Ui/MenuStage.h"

#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// What stands behind the menus and the results: a corner of a caged street pitch at night, lit in
// the colours of whoever is on show, with the captains themselves on it.
namespace SuperStrikers
{

	class Showcase
	{

	  public:

		using Shot = MenuShot;

		// The picture's settings, after the scene's look was entered.
		static void Light(Engine::Scene& scene);

		void Build(Engine::Scene& scene);

		// Teams on show; -1: nobody there. Cheap when nothing changes.
		void Show(Engine::Scene& scene, int first, int second = -1, int slot = 1);

		// What the first of them does: a goal celebrated, a defeat taken.
		void Play(Action action, int variant);

		void Update(Engine::Scene& scene, float realDt, Shot shot);

		// Everything on show can be drawn.
		bool Ready(Engine::Scene& scene) const;

		void Destroy(Engine::Scene& scene);

	  private:

		void Colour(Engine::Scene& scene);
		void Stand();

		Engine::SceneInsert backdrop; // The street and its lamps, from Scenes/Menu.swimscene.
		MenuStage stage;			 // Where everybody stands, and the camera.
		bool thick = false;			 // Its shadows are whole.
		std::array<int, 2> teams{ -1, -1 };
		int slots = 1; // Of the first one.
		std::array<ShowFigure, 2> figures;
		bool asked = false; // For the whole cast.
		std::uint64_t serial = 0; // UiRuntime::GetSerial the figures were made under.
		Shot shotNow = Shot::Title;
		glm::vec3 eye{ 0.0f };
		glm::vec3 target{ 0.0f };
		float fieldOfView = 36.0f;
		float time = 0.0f;
		bool placed = false; // The camera.
		bool shownOnce = false;

	};

} // namespace SuperStrikers
