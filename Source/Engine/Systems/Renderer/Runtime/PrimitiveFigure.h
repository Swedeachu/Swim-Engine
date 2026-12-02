#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace Engine
{

	// A stand-in for a character: a 1.8 m figure made of primitives, each bound to one bone of a 16-joint skeleton.
	// Origin at the feet, facing -Z. Its poses are procedural: idle, stride, crouch and
	// airborne, blended from how it moves.
	class PrimitiveFigure
	{

	  public:

		static constexpr std::uint32_t JointCount = 16;

		struct Motion
		{
			glm::vec3 Velocity{ 0.0f }; // In the figure's own space.
			bool Grounded = true;
			float LookPitch = 0.0f; // Radians, up is positive.
			float Crouch = 0.0f;	// 0 .. 1.
			bool Armed = false;		// Aims what it carries along LookPitch, with both hands.
		};

		static ProceduralMeshes::SkinnedMeshData BuildMesh();

		void Update(float dt, const Motion& motion);

		// Row-major joint model x inverse bind (SkinnedMeshRenderer::Palette).
		std::vector<std::array<float, 12>> ComputePalette() const;

		// The middle of the right hand, in the figure's space.
		glm::vec3 GetRightHand() const;

	  private:

		std::array<glm::mat4, JointCount> ComputeJoints() const;

		Motion current;
		float stride = 0.0f;
		float time = 0.0f;
		float moving = 0.0f; // 0 .. 1 blends.
		float airborne = 0.0f;
		float armed = 0.0f;

	};

} // namespace Engine
