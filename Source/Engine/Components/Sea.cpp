#include "Engine/Components/Sea.h"

#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsBuoyancy.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Features/Ocean.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <array>

namespace Engine
{

	namespace
	{

		// A scene destroys its entities before its physics world, and is left before the renderer
		// goes, so both are there when this is destroyed.
		struct SeaPresence
		{
			std::shared_ptr<OceanSurface> Surface;
			FrameRenderer* Renderer = nullptr;
			PhysicsWorld* World = nullptr;
			FluidVolumeHandle Fluid;
			float Height = 0.0f;

			~SeaPresence()
			{
				if (Renderer)
				{
					Renderer->RemoveFeature(Surface.get());
				}

				if (World)
				{
					World->RemoveFluidVolume(Fluid);
				}
			}
		};

		std::array<float, 3> ToArray(const glm::vec3& v)
		{
			return { v.x, v.y, v.z };
		}

	} // namespace

	void ApplySeas(Scene& scene)
	{
		auto& registry = scene.GetRegistry();
		const RenderServices* render = scene.GetRenderServices();
		PhysicsWorld* world = scene.GetPhysicsWorld();

		for (const auto [entity, sea, transform] : registry.view<Sea, Transform>().each())
		{
			if (!sea.Presence)
			{
				sea.Surface = std::make_shared<OceanSurface>();
				auto presence = std::make_shared<SeaPresence>();
				presence->Surface = sea.Surface;

				if (render && render->HasRenderer())
				{
					presence->Renderer = render->Renderer;
					presence->Renderer->AddFeature(sea.Surface);
				}

				sea.Presence = std::move(presence);
			}

			const float height = transform.GetWorldPosition(registry).y;
			auto& surface = sea.Surface->Settings;
			surface.Height = height;
			surface.Roughness = sea.Roughness;
			surface.Foam = sea.Foam;
			surface.DeepColor = ToArray(sea.DeepColor);
			surface.ScatterColor = ToArray(sea.ScatterColor);
			surface.FoamColor = ToArray(sea.FoamColor);
			auto& waves = sea.Surface->Simulation->Settings;
			waves.WindSpeed = sea.WindSpeed;
			waves.WindDirectionDegrees = sea.WindDirection;
			waves.Amplitude = sea.WaveHeight;
			waves.Choppiness = sea.Choppiness;
			auto& presence = *static_cast<SeaPresence*>(sea.Presence.get());

			if (world && (presence.World != world || presence.Height != height))
			{
				if (presence.World == world)
				{
					world->RemoveFluidVolume(presence.Fluid);
				}

				FluidVolumeDesc fluid;
				fluid.Surface = MakeOceanFluidSurface(sea.Surface->Simulation, height);
				presence.Fluid = world->AddFluidVolume(std::move(fluid));
				presence.World = world;
				presence.Height = height;
			}
		}
	}

	Sea* FindSea(Scene& scene)
	{
		for (const auto [entity, sea] : scene.GetRegistry().view<Sea>().each())
		{
			return &sea;
		}

		return nullptr;
	}

} // namespace Engine
