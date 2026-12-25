#pragma once

#include "Engine/Systems/Entity/Behavior.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Sandbox
{

	// Poses a GPU-skinned column (Models/Tentacle.glb) as a swaying
	// tentacle: each joint bends a little more than the one below it, in a travelling
	// sine wave. Writes SkinnedMeshRenderer::Palette (joint model x inverse bind) and bumps
	// its PoseRevision; the SkinningSystem deforms the mesh on the GPU.
	class TentacleAnimator : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		static constexpr const char* File = "Models/Tentacle.glb"; // Tools/Bake makes it, this tall:
		static constexpr float FileHeight = 2.6f;
		static constexpr std::uint32_t Joints = 5;

		float Height = 2.6f; // Metres.
		float Phase = 0.0f;	 // Two with the same one sway together.
		glm::vec3 Color{ 0.402f, 0.045f, 0.188f };

		int Init() override;

		void Update(double dt) override;

		// The palette of a pose at time t (tests use it directly).
		static std::vector<std::array<float, 12>> ComputePalette(std::uint32_t joints, float height, float t, float phase);

	  private:

		float time = 0.0f;

	};

} // namespace Sandbox
