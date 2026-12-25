#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"

#include <glm/glm.hpp>

namespace MarbleRun
{

	// Light that turns around the ring once it is open (Shaders/RingGlow.slang).
	class RingGlow : public Engine::RenderFeature
	{

	  public:

		// What the game sets; the renderer reads a copy (RenderFeature::Extract).
		struct Look
		{
			glm::vec3 Center{ 0.0f };
			glm::vec3 Right{ 1.0f, 0.0f, 0.0f }; // To the edge of the light.
			glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
			glm::vec3 Color{ 1.0f };
			float Strength = 0.0f; // 0: nothing is drawn.
		};

		std::string_view GetName() const override { return "RingGlow"; }

		void Extract() override { drawn = Next; }

		std::uint32_t GetGeometryPasses() const override;

		Engine::RenderGeometryResources PrepareGeometry(Engine::RenderFeatureContext& context) override;

		void DrawGeometry(Engine::RenderFeatureDrawContext& context) override;

		Look Next;

	  private:

		Look drawn;
		float time = 0.0f;

	};

} // namespace MarbleRun
