#include "Engine/Systems/Camera/CameraSystem.h"

namespace Engine
{

	void CameraSystem::SetSurfaceSize(std::uint32_t width, std::uint32_t height)
	{
		if (width == 0 || height == 0)
		{
			return; // Minimized: keep the last aspect.
		}

		surfaceWidth = width;
		surfaceHeight = height;
		camera.SetAspect(mainViewport.Aspect(width, height));
	}

	void CameraSystem::SetMainViewport(const ViewportRect& viewport)
	{
		mainViewport = viewport.Clamped();
		camera.SetAspect(mainViewport.Aspect(surfaceWidth, surfaceHeight));
	}

	CameraRay CameraSystem::ScreenPointToRay(float x, float y) const
	{
		const PixelRect p = GetMainViewportPixels();
		return camera.ScreenPointToRay(
			x - static_cast<float>(p.X), y - static_cast<float>(p.Y), static_cast<float>(p.Width), static_cast<float>(p.Height));
	}

	bool CameraSystem::ConsumeCameraCut()
	{
		const bool value = cut;
		cut = false;
		return value;
	}
	std::optional<glm::vec3> CameraSystem::WorldToScreen(const glm::vec3& world) const
	{
		const PixelRect p = GetMainViewportPixels();
		auto screen = camera.WorldToScreen(world, static_cast<float>(p.Width), static_cast<float>(p.Height));

		if (screen)
		{
			screen->x += static_cast<float>(p.X);
			screen->y += static_cast<float>(p.Y);
		}

		return screen;
	}

	glm::vec3 CameraSystem::ScreenToWorld(float x, float y, float distance) const
	{
		const PixelRect p = GetMainViewportPixels();
		return camera.ScreenToWorld(
			x - static_cast<float>(p.X), y - static_cast<float>(p.Y), distance, static_cast<float>(p.Width), static_cast<float>(p.Height));
	}

} // namespace Engine
