#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Audio/SceneAudio.h"
#include "Engine/Systems/Scene/SceneLook.h"

#include "Engine/Systems/UI/UiDocument.h"

#include <entt/entt.hpp>

#include <memory>
#include <string>
#include <vector>

namespace Game
{

	// The startup scene: pick a demo. Each demo's pause screen (Escape) leads back here.
	class MainMenu : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void BuildBackdrop();

		void BuildMenu();

		Engine::SceneLook look;
		Engine::SceneAudio sounds;
		std::vector<entt::entity> rings;
		float time = 0.0f;
		// A game picked but not ready to show anything yet: the menu stays, alive, until it is.
		int shownFor = 0;	  // Frames.
		bool leaving = false; // On the way.
		int pending = -1;
		std::shared_ptr<Swim::UI::UiDocument> menu;
		std::vector<Swim::UI::UiNodeId> kinds;

		void Pick(std::size_t demo);

	};

} // namespace Game
