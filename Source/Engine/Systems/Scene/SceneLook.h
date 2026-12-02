#pragma once

#include "Engine/Systems/Camera/Camera.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

#include <memory>
#include <optional>

namespace Engine
{

	class Scene;

	// The render settings and camera outlive scenes. A scene that changes them calls Enter
	// first thing in Init and Leave last in Exit, so the next scene starts from what was there
	// before, and coming back (or reloading) finds the scene's own look again.
	class SceneLook
	{

	  public:

		// True the first time: the scene applies its look. Later calls bring back its own.
		bool Enter(Scene& scene);

		void Leave(Scene& scene);

	  private:

		struct Look
		{
			std::unique_ptr<RenderSettings> Settings;
			std::optional<Camera> Camera;
		};

		static Look Capture(const Scene& scene);

		static void Apply(const Scene& scene, const Look& look);

		Look outer;
		Look own;
		bool entered = false;
		bool visited = false;

	};

} // namespace Engine
