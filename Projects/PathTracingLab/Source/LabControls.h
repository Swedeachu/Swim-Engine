#pragma once

#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

#include <memory>
#include <optional>

namespace PathTracingLab
{

	// Shows the scene path traced, and the keys to look at how:
	//
	// P: raster / path traced. B: 0 / 1 / 3 / 6 bounces. V: debug views. D: upscaling. R: reference
	// (accumulate without clamps while the view is still). L: the point lights on / off.
	class LabControls : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		bool PathTraced = true;
		int Bounces = 3;
		Engine::EntityRef PointLights; // The lights under this entity are what L switches.

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void ShowStatus();

		void SwitchLights();

		std::optional<Engine::RenderSettings> saved; // From before the lab, put back on exit.
		std::unique_ptr<Engine::UiPage> help; // The keys, and what is on.
		float statusTimer = 0.0f;

	};

} // namespace PathTracingLab
