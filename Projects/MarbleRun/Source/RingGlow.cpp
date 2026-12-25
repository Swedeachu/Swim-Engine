#include "RingGlow.h"

namespace MarbleRun
{

	std::uint32_t RingGlow::GetGeometryPasses() const
	{
		return Engine::RenderGeometryPassBit(Engine::RenderGeometryPass::Transparent);
	}

	Engine::RenderGeometryResources RingGlow::PrepareGeometry(Engine::RenderFeatureContext& context)
	{
		time = context.View().Time;
		return {};
	}

	void RingGlow::DrawGeometry(Engine::RenderFeatureDrawContext& context)
	{
		if (drawn.Strength <= 0.0f)
		{
			return;
		}

		struct
		{
			glm::vec4 Center;
			glm::vec4 Right;
			glm::vec4 Up;
			glm::vec4 Color;
		} constants{ glm::vec4(drawn.Center, time), glm::vec4(drawn.Right, drawn.Strength), glm::vec4(drawn.Up, 0.0f), glm::vec4(drawn.Color, 0.0f) };
		context.Program("RingGlow").Constants(constants).Draw(6);
	}

} // namespace MarbleRun
