#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Audio/SceneAudio.h"
#include "Engine/Systems/Scene/SceneLook.h"

#include <entt/entt.hpp>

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

	};

} // namespace Game
