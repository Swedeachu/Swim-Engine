#pragma once

#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>

namespace Engine
{
	class UiPage;
} // namespace Engine

namespace Portals
{

	// One card of the menu: an entity under the one with the ChamberMenu.
	struct MenuChoice
	{
		std::string Title;
		std::string Text;
		std::string Scene; // Its file in the project.
		glm::vec3 Color{ 0.25f, 1.0f, 0.72f };
	};

	// The first screen: a card for each MenuChoice below its entity.
	class ChamberMenu : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		std::string Title;
		std::string Text;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		std::shared_ptr<Engine::UiPage> page;
		std::string chosen; // Buttons only note it: the document is in use while they are handled.

	};

	void RegisterMenuTypes(Engine::TypeRegistry& types);

} // namespace Portals
