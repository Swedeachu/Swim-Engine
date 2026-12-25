#pragma once

#include <entt/entt.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace Swim::UI
{
	class UiDocument;
}

namespace Engine
{

	class Scene;
	class SceneDocument;
	class TypeRegistry;
	class UiView;
	struct UiCanvas;
	struct UiScreen;

	// How a scene shows the interfaces among its entities (UiElements.h). One in the scene's
	// registry context, if there is any; a scene that is played needs none.
	struct SceneUiOptions
	{
		bool Visible = true;
		bool Interactive = true;
		bool Looping = true;
		// The editor: read from the scene as data, whose order is the one shown, not from the live
		// entities. Null for those.
		const SceneDocument* Document = nullptr;
		const TypeRegistry* Types = nullptr;
		std::uint64_t Revision = 0; // Of the document.
	};

	// Shows them as they are now. Every frame; UpdateSceneWorld does.
	void UpdateSceneUi(Scene& scene, float seconds);

	UiCanvas MakeUiCanvas(const UiScreen& screen, const std::shared_ptr<Swim::UI::UiDocument>& document);

	// What shows the interface of this entity: one with a UiScreen, or a UiElement in none. Null for
	// others, and before the first update.
	UiView* GetSceneUi(Scene& scene, entt::entity entity);

	std::vector<entt::entity> GetSceneUis(Scene& scene); // All that have one.

} // namespace Engine
