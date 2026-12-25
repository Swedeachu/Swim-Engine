#pragma once

#include "Engine/Math/ViewportRect.h"
#include "Engine/Systems/Camera/Camera.h"

#include <cstdint>
#include <functional>

namespace Engine
{

	// Owns the main camera that the renderer draws the active scene from. Camera
	// controllers (FlyCameraController, gameplay cameras) move it; the engine keeps its
	// aspect in sync with the main viewport (the render surface, or the part of it the scene
	// is drawn into). A camera cut (teleport, scene change)
	// tells the renderer to drop temporal history (TAA, occlusion, exposure adaptation).
	class CameraSystem
	{

	  public:

		Camera& GetCamera() { return camera; }

		const Camera& GetCamera() const { return camera; }

		void SetSurfaceSize(std::uint32_t width, std::uint32_t height);

		std::uint32_t GetSurfaceWidth() const { return surfaceWidth; }

		std::uint32_t GetSurfaceHeight() const { return surfaceHeight; }

		// Where the scene is drawn in the window (default: all of it); the UI still covers the
		// whole window. The camera's aspect follows it and screen points map through it.
		void SetMainViewport(const ViewportRect& viewport);

		const ViewportRect& GetMainViewport() const { return mainViewport; }

		// The main viewport in surface pixels.
		PixelRect GetMainViewportPixels() const { return mainViewport.ToPixels(surfaceWidth, surfaceHeight); }

		// Ray through a pixel of the render surface (top-left origin; mapped through the main
		// viewport, so points outside it give rays outside the view).
		CameraRay ScreenPointToRay(float x, float y) const;

		// Camera::WorldToScreen / ScreenToWorld on the render surface (through the main viewport).
		std::optional<glm::vec3> WorldToScreen(const glm::vec3& world) const;

		glm::vec3 ScreenToWorld(float x, float y, float distance) const;

		void RequestCameraCut() { cut = true; }

		// Returns and clears the pending cut.
		bool ConsumeCameraCut();

		// Runs right before the renderer reads the camera for a frame, after that frame's input
		// was dispatched. With pipelined rendering a frame is read at the start of the next
		// tick, so a controller can apply the newest look input here instead of a tick late
		// (aiming feels a frame more direct). Empty: none. One at a time; the owner clears it.
		void SetLateUpdate(std::function<void(Camera&)> update) { lateUpdate = std::move(update); }

		// Off while something else than the game looks through the camera (a tool's free view).
		void SetLateUpdateEnabled(bool enabled) { lateUpdates = enabled; }

		void RunLateUpdate()
		{
			if (lateUpdate && lateUpdates)
			{
				lateUpdate(camera);
			}
		}

	  private:

		Camera camera;
		std::uint32_t surfaceWidth = 1280;
		std::uint32_t surfaceHeight = 720;
		ViewportRect mainViewport;
		bool cut = true; // The first frame is a cut.
		std::function<void(Camera&)> lateUpdate;
		bool lateUpdates = true;

	};

} // namespace Engine
