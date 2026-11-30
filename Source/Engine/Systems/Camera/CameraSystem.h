#pragma once

#include "Engine/Math/ViewportRect.h"
#include "Engine/Systems/Camera/Camera.h"

#include <cstdint>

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

	  private:

		Camera camera;
		std::uint32_t surfaceWidth = 1280;
		std::uint32_t surfaceHeight = 720;
		ViewportRect mainViewport;
		bool cut = true; // The first frame is a cut.

	};

} // namespace Engine
