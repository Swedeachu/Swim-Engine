#pragma once

#include <glm/glm.hpp>

#include <memory>

namespace Engine
{

	class OceanSurface;
	class Scene;

	// Open water without end at the entity's height. Bodies that float (Rigidbody::buoyant) ride
	// on its waves. The surface is made with the renderer that the scene has; a game that changes
	// the numbers while it runs calls ApplySeas after.
	struct Sea
	{
		float WindSpeed = 10.0f; // m/s: how rough it is.
		float WindDirection = 30.0f; // Degrees, from +X toward +Z.
		float WaveHeight = 1.0f;
		float Choppiness = 1.0f;
		float Foam = 1.0f;
		float Roughness = 0.06f;
		glm::vec3 DeepColor{ 0.004f, 0.016f, 0.026f };
		glm::vec3 ScatterColor{ 0.03f, 0.2f, 0.17f };
		glm::vec3 FoamColor{ 0.8f, 0.84f, 0.86f };

		// Never null once applied, also without a renderer (it is flat then).
		std::shared_ptr<OceanSurface> Surface;

		// Takes the surface away from the renderer and the physics world with the entity.
		std::shared_ptr<void> Presence;
	};

	// Puts the numbers of the scene's seas to use, and lets them carry what floats as soon as
	// there is a physics world. The editor and the player call it each frame.
	void ApplySeas(Scene& scene);

	// The first sea of the scene, or null.
	Sea* FindSea(Scene& scene);

} // namespace Engine
