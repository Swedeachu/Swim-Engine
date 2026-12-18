#pragma once
#include "Engine/Runtime/PauseMenu.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"

#include <optional>

namespace Game
{

	// A room for the path tracer (RenderSettings::Lighting = PathTraced): an open box with red and
	// green walls and a skylight the sun shines through, a row of spheres from mirror to rough in
	// metal and in plastic, an emissive panel, coloured point lights, glass and a spinning block.
	//
	// P: raster / path traced. B: 0 / 1 / 3 / 6 bounces. V: debug views. R: reference (accumulate
	// without clamps while the view is still). L: the point lights on / off. Right mouse + WASD: fly.
	class PathTracingLab : public Engine::Scene
	{
	  public:
		using Engine::Scene::Scene;

		int Init() override;
		void Update(double dt) override;
		int Exit() override;

	  private:
		void BuildRoom();
		void BuildHelp();
		void ShowStatus();

		Engine::SceneLook look;
		Engine::PauseMenu pause;
		std::optional<Engine::RenderSettings> saved; // The settings before the lab, put back on exit.
		std::vector<entt::entity> pointLights;
		entt::entity statusEntity = entt::null;
		std::shared_ptr<Swim::UI::UiDocument> statusDocument;
		Swim::UI::UiNodeId statusLabel{};
		std::string lastStatus;
		float statusTimer = 0.0f;
	};

} // namespace Game
