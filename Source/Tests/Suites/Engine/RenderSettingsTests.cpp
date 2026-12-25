#include "Tests/Framework/Test.h"

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

namespace
{

	SWIM_TEST("Render.Settings", "ResetEnvironmentForgetsThePlaceAndKeepsTheQuality")
	{
		Engine::RenderSettings settings;
		const Engine::RenderSettings fresh;
		settings.Rain = fresh.Rain;
		settings.EnvironmentIntensity = 7.0f;
		settings.MinimumLight = 0.4f;
		settings.Sharpening = 0.35f;
		settings.ResetEnvironment();
		SWIM_CHECK_EQUAL(settings.EnvironmentIntensity, fresh.EnvironmentIntensity);
		SWIM_CHECK_EQUAL(settings.MinimumLight, fresh.MinimumLight);
		SWIM_CHECK_EQUAL(settings.Sharpening, 0.35f); // The player's own choice.
	}

} // namespace
