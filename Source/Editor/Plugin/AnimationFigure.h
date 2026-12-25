#pragma once

#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Scene/Scene.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace SwimEditor
{

	// The figure at the origin that most games' PluginAnimationStage shows: skinned meshes, each with a palette.
	class AnimationFigure
	{

	  public:

		using Palette = std::vector<std::array<float, 12>>;

		struct Layer
		{
			std::string Mesh; // As SkinnedMeshRenderer has them.
			std::uint32_t MaterialSet = 0;
			std::uint32_t Skeleton = 0; // Which palette it takes, when they differ.
		};

		// `get` gives the layers of another character, or none while they are being read: the one before stays until
		// then. `pose` fills one palette.
		bool Show(Engine::Scene& scene, int character, const std::function<std::vector<Layer>()>& get, const std::function<void(std::uint32_t skeleton, Palette& palette)>& pose)
		{
			++revision;

			if (shown != character)
			{
				const std::vector<Layer> layers = get();

				if (layers.empty())
				{
					return false;
				}

				Clear(&scene);
				shown = character;

				for (const Layer& layer : layers)
				{
					const entt::entity body = scene.CreateEntity("Figure");
					scene.AddComponent<Engine::Transform>(body, Engine::Transform(glm::vec3(0.0f), glm::vec3(1.0f)));
					Engine::SkinnedMeshRenderer skin;
					skin.Mesh = layer.Mesh;
					skin.MaterialSet = layer.MaterialSet;
					pose(layer.Skeleton, skin.Palette);
					skin.PoseRevision = revision;
					scene.AddComponent<Engine::SkinnedMeshRenderer>(body, std::move(skin));
					bodies.emplace_back(body, layer.Skeleton);
				}

				return true;
			}

			for (const auto& [body, skeleton] : bodies)
			{
				if (auto* skin = scene.GetRegistry().valid(body) ? scene.GetRegistry().try_get<Engine::SkinnedMeshRenderer>(body) : nullptr)
				{
					pose(skeleton, skin->Palette);
					skin->PoseRevision = revision;
				}
			}

			return true;
		}

		// Null: the scene is gone, and they with it.
		void Clear(Engine::Scene* scene)
		{
			for (const auto& [body, skeleton] : bodies)
			{
				if (scene && scene->GetRegistry().valid(body))
				{
					scene->DestroyEntity(body);
				}
			}

			bodies.clear();
			shown = -1;
		}

	  private:

		std::vector<std::pair<entt::entity, std::uint32_t>> bodies;
		int shown = -1;
		std::uint64_t revision = 0;

	};

} // namespace SwimEditor
