#include "Chambers/ChamberTypes.h"

#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <iostream>
#include <utility>

namespace Portals
{

	namespace
	{

		std::shared_ptr<const Engine::SceneDocument>& Played()
		{
			static std::shared_ptr<const Engine::SceneDocument> document;
			return document;
		}

	} // namespace

	void RegisterChamberTypes(Engine::TypeRegistry& types)
	{
		const std::string category = "Portals";
		types.Component<ChamberPart>("Chamber Part", { .Category = category, .Tooltip = "Makes a cube a piece of the chamber." })
			.Field("Kind", &ChamberPart::Kind,
				{ .Tooltip = "Ceramic takes rifts, the others do not. Hazard and Glow are lamps; nothing touches Glow.",
					.Choices = { "Ceramic", "Stone", "Metal", "Hazard", "Glow" } });
		types.Component<ChamberStart>("Chamber Start",
				 { .Category = category, .Tooltip = "Where the player steps in, looking the way this entity does. A scene that has one is played as a chamber." })
			.Field("First", &ChamberStart::First, { .Tooltip = "The game begins here." })
			.Field("AreaMin", &ChamberStart::AreaMin,
				{ .Tooltip = "Once the player has stood in this box around the entity, a fall leads back here. As large as nothing: never.", .Step = 0.05 })
			.Field("AreaMax", &ChamberStart::AreaMax, { .Step = 0.05 });
		types.Component<ChamberProp>("Chamber Prop",
				 { .Category = category, .Tooltip = "Can be carried and goes through rifts. Needs a Mesh and a dynamic Rigidbody." })
			.Field("Color", &ChamberProp::Color, { .Tooltip = "Of what is left of it as it dissolves.", .Flags = Engine::FieldFlags::Color });
		types.Component<ChamberPlatform>("Chamber Platform",
				 { .Category = category, .Tooltip = "Carries the player to and fro. Needs a kinematic Rigidbody." })
			.Field("Travel", &ChamberPlatform::Travel, { .Tooltip = "Metres, from where it stands.", .Step = 0.05 })
			.Field("Seconds", &ChamberPlatform::Seconds, { .Tooltip = "There and back.", .Min = 0.5, .Step = 0.05 });
		types.Component<ChamberDoor>("Chamber Door",
				 { .Category = category, .Tooltip = "Opens while a Chamber Plate that leads to it is pressed. Needs a kinematic Rigidbody." })
			.Field("Travel", &ChamberDoor::Travel, { .Tooltip = "Metres, when it opens.", .Step = 0.05 })
			.Field("OpenSeconds", &ChamberDoor::OpenSeconds, { .Min = 0.05, .Step = 0.01 })
			.Field("CloseSeconds", &ChamberDoor::CloseSeconds, { .Min = 0.05, .Step = 0.01 });
		types.Component<ChamberPlate>("Chamber Plate",
				 { .Category = category, .Tooltip = "Pressed while the player or a prop is on it. As wide as the entity is scaled; no rift fits there." })
			.Field("Door", &ChamberPlate::Door);
		types.Component<ChamberBeacon>("Chamber Beacon", { .Category = category, .Tooltip = "The goal." })
			.Field("Reach", &ChamberBeacon::Reach, { .Tooltip = "Metres.", .Min = 0.1, .Step = 0.02 });
		types.Component<ChamberWater>("Chamber Water",
				 { .Category = category, .Tooltip = "Water nobody survives, as wide as the entity is scaled. Its surface is at the entity's height." })
			.Field("Depth", &ChamberWater::Depth, { .Tooltip = "Metres below the surface that still count.", .Min = 0.1, .Step = 0.1 });
		types.Component<EndlessChambers>("Endless Chambers",
				 { .Category = category, .Tooltip = "Makes this scene the endless chambers: the game designs one after the other when it is played." })
			.Field("Seed", &EndlessChambers::Seed, { .Tooltip = "The same number gives the same chambers. 0: others each time." })
			.Field("Difficulty", &EndlessChambers::Difficulty,
				{ .Tooltip = "Of the first one. Each one after it is a step harder.", .Min = 0, .Max = 6, .Flags = Engine::FieldFlags::Slider })
			.Field("SmallFirst", &EndlessChambers::SmallFirst, { .Tooltip = "Begins with a small one around a single idea." });
	}

	void SetPlayedScene(std::shared_ptr<const Engine::SceneDocument> document) { Played() = std::move(document); }

	std::shared_ptr<const Engine::SceneDocument> GetPlayedScene(
		const Engine::ProjectFiles* files, const char* component, const std::string& otherwise)
	{
		if (const auto& played = Played(); played &&
			std::any_of(played->GetEntities().begin(), played->GetEntities().end(),
				[&](const Engine::EntityRecord& record)
				{
					return record.Find(component) && played->IsEnabled(record.Id);
				}))
		{
			return played;
		}

		std::string error = "there is no project";
		auto read = files ? files->ReadScene(otherwise, &error) : std::nullopt;

		if (!read)
		{
			std::cerr << "[Portals] " << otherwise << ": " << error << '\n';
			return nullptr;
		}

		return std::make_shared<const Engine::SceneDocument>(std::move(*read));
	}

} // namespace Portals
