#include "Engine/Systems/Scene/SceneLook.h"

#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <utility>

namespace Engine
{

	SceneLook::Look SceneLook::Capture(const Scene& scene)
	{
		Look look;

		if (const auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			look.Settings = std::make_unique<RenderSettings>(*render->Settings);
		}

		if (const auto* cameras = scene.GetCameraSystem())
		{
			look.Camera = cameras->GetCamera();
		}

		return look;
	}

	void SceneLook::Apply(const Scene& scene, const Look& look)
	{
		if (const auto* render = scene.GetRenderServices(); render && render->Settings && look.Settings)
		{
			*render->Settings = *look.Settings;
		}

		if (auto* cameras = scene.GetCameraSystem(); cameras && look.Camera)
		{
			auto& camera = cameras->GetCamera();
			const float aspect = camera.GetAspect(); // The window's, not the look's.
			camera = *look.Camera;
			camera.SetAspect(aspect);
			cameras->RequestCameraCut();
		}
	}

	bool SceneLook::Enter(Scene& scene)
	{
		const bool first = !visited;
		outer = Capture(scene);
		entered = true;
		visited = true;

		if (!first)
		{
			Apply(scene, own);
		}

		return first;
	}

	void SceneLook::Leave(Scene& scene)
	{
		if (!std::exchange(entered, false))
		{
			return;
		}

		own = Capture(scene);
		Apply(scene, outer);
	}

} // namespace Engine
