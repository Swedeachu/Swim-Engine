#pragma once

#include "Engine/Math/Rotation.h"
#include "Engine/Systems/Renderer/Particles/ParticleSettings.h"

#include <glm/glm.hpp>

#include <array>

namespace Portals::PortalSceneDetail
{

	using Engine::RotationFromY;
	using Engine::RotationFromZ;
	using Engine::YawOf;

	// The rifts: mint and magenta, each with a second hue in its rim (linear).
	inline const std::array<glm::vec3, 2> RiftColors{ glm::vec3(0.25f, 1.0f, 0.72f), glm::vec3(1.0f, 0.2f, 0.62f) };
	inline const std::array<glm::vec3, 2> RiftAccents{ glm::vec3(0.75f, 1.0f, 0.3f), glm::vec3(0.62f, 0.25f, 1.0f) };

	// Copies that are not needed wait here, out of sight.
	inline constexpr glm::vec3 Parked{ 0.0f, -400.0f, 0.0f };

	// Where the caster is gripped, in its own space, and its size in the figure's hands.
	inline constexpr glm::vec3 CasterGrip{ 0.0f, -0.08f, 0.1f };
	inline constexpr float HeldCasterScale = 1.25f;

	inline Swim::Render::ParticleCurve Curve(float start, float middle, float end)
	{
		Swim::Render::ParticleCurve curve;
		curve.KeyCount = 3;
		curve.Times = { 0.0f, 0.35f, 1.0f, 1.0f };
		curve.Values = { start, middle, end, end };
		return curve;
	}

} // namespace Portals::PortalSceneDetail
