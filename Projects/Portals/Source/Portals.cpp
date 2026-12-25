#include "Chambers/ChamberBuilders.h"
#include "Chambers/ChamberTypes.h"
#include "Menu/ChamberMenu.h"
#include "Scenes/PortalEndless.h"
#include "Scenes/PortalLab.h"

#include "Engine/Systems/Project/GameModule.h"

// What the editor and a program of the game see of it (Docs/Portals.md).
SWIM_GAME(Portals)
{
	Portals::RegisterChamberTypes(types);
	Portals::RegisterMenuTypes(types);
	types.Builder(
		[](const Engine::TypeContext& context, bool running) -> std::unique_ptr<Engine::SceneBuilder>
		{
			if (running)
			{
				return std::make_unique<Portals::ChamberPlay>(context);
			}

			return std::make_unique<Portals::ChamberPreview>(context);
		});
	types.SceneClass<Portals::PortalLab>("PortalLab");
	types.SceneClass<Portals::PortalEndless>("PortalEndless");
	types.AtEnd(
		[](bool)
		{
			Portals::SetPlayedScene(nullptr);
		});
}
