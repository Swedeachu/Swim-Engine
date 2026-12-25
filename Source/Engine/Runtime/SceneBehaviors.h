#pragma once

#include "Engine/Runtime/PauseMenu.h"
#include "Engine/Systems/Camera/FlyCameraController.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

// Behaviours that a scene file can use without any game code (EngineTypes.cpp makes them known).
namespace Engine
{

	class TypeRegistry;

	// Flies the entity's Camera about (FlyCameraController has the keys). It starts where the
	// entity stands in the scene. Not while the interface has the mouse or the keyboard.
	class FlyCamera : public FlyCameraController
	{

	  public:

		FlyCamera(Scene* scene, entt::entity owner) : FlyCameraController(scene, owner) {}

		int Init() override;

		void Update(double dt) override;

	  private:

		// The camera that is shown and the entity's are one while this runs.
		void Keep();

	};

	// Escape opens the pause menu. On an entity of its own: it runs while the game is paused, and
	// so would everything else there.
	class PauseMenuBehavior : public Behavior
	{

	  public:

		using Behavior::Behavior;

		std::string Title;
		std::vector<std::string> Lines;
		std::string MenuScene;
		std::string MenuTitle = "Main menu";

		int Awake() override;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

		bool UsesRealTime() const override { return true; }

		bool IsOpen() const { return menu.IsOpen(); }

	  private:

		PauseMenu menu;

	};

	// Words in the world that always face the camera, at the entity's place.
	class WorldLabel : public Behavior
	{

	  public:

		using Behavior::Behavior;

		std::string Text = "Label";
		float Size = 26.0f; // Of the letters, in pixels of its own.
		glm::vec4 Color{ 0.93f, 0.95f, 1.0f, 1.0f };
		glm::vec4 Background{ 0.002f, 0.003f, 0.004f, 0.85f };
		float Scale = 0.65f; // On the screen, however far away. 0: as large as MetresPerPixel makes it.
		float MetresPerPixel = 0.009f;
		float FadeStart = 45.0f;
		float FadeEnd = 70.0f;

		int Init() override;

	};

	void RegisterSceneBehaviors(TypeRegistry& types);

} // namespace Engine
