#pragma once

#include "Engine/Systems/Renderer/Runtime/SceneOverlay.h"

#include <array>

namespace Engine
{

	// An editor camera for preview panels: a perspective orbit around a target, or an
	// orthographic view (top-down with SetTopDown). Build gives the row-major View and reverse-Z
	// Projection for a SceneViewportScene, as an OverlayView for overlays, picking and gizmos.
	// Angles are degrees: Yaw turns around +Y (0 looks along -Z), Pitch looks down (90 is
	// straight down, with -Z up on screen).
	struct OrbitCamera
	{
		std::array<float, 3> Target{ 0.0f, 0.0f, 0.0f };
		float Yaw = 45.0f;
		float Pitch = 30.0f;
		float Distance = 10.0f;	   // From the target (perspective).
		float FieldOfView = 50.0f; // Vertical, perspective.
		bool Orthographic = false;
		float OrthographicHeight = 10.0f; // World units shown top to bottom.
		float Near = 0.05f;
		float Far = 2000.0f;

		OverlayView Build(float width, float height) const;

		// The eye's world position (orthographic: far enough back to see everything to Far / 2).
		std::array<float, 3> Eye() const;

		// Drags turn the view: degreesPerPixel per pointer pixel; pitch stays within +-90.
		void Orbit(float deltaXPixels, float deltaYPixels, float degreesPerPixel = 0.3f);

		// Moves the target so the scene follows the pointer (pixels in a view of that height).
		void Pan(float deltaXPixels, float deltaYPixels, float viewHeightPixels);

		// Wheel steps towards (positive) or away from the target.
		void Zoom(float steps, float factorPerStep = 1.15f);

		// Orthographic, straight down, -Z up on screen.
		void SetTopDown();

		// Looks at a sphere so it fills the view.
		void Frame(const std::array<float, 3>& center, float radius);
	};

} // namespace Engine
