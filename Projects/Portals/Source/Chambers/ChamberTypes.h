#pragma once

#include "Chambers/PortalParts.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace Engine
{
	class ProjectFiles;
	class SceneDocument;
}

// What a chamber made by hand is put together from in the editor. Any scene of the project with a
// Chamber Start is one: PortalLab plays it. Lights, models, particles and behaviours beside these
// are there in the game too.
namespace Portals
{

	// A cube of the scene as a floor, wall or lamp, wherever it is and whatever its size.
	struct ChamberPart
	{
		PartKind Kind = PartKind::Stone;
	};

	// Where the player steps in, and looks the way the entity does.
	struct ChamberStart
	{
		bool First = false; // Else a place to come back to, from when the player has stood in the area.
		glm::vec3 AreaMin{ 0.0f }; // From the entity, along the world's axes.
		glm::vec3 AreaMax{ 0.0f };
	};

	// Something with a mesh and a rigidbody that can be carried, and goes through rifts.
	struct ChamberProp
	{
		glm::vec3 Color{ 0.5f }; // Of what is left as it dissolves.
	};

	struct ChamberPlatform
	{
		glm::vec3 Travel{ 0.0f, 0.0f, -9.0f }; // From where it stands, and back.
		float Seconds = 9.0f;				   // There and back.
	};

	struct ChamberDoor
	{
		glm::vec3 Travel{ 0.0f, 3.9f, 0.0f }; // When it opens.
		float OpenSeconds = 0.714f;
		float CloseSeconds = 1.43f;
	};

	// Holds a door open while the player or a prop is on it.
	struct ChamberPlate
	{
		Engine::EntityRef Door;
	};

	struct ChamberBeacon
	{
		float Reach = 1.4f; // How near the player has to come.
	};

	// Deadly water: as wide as the entity is scaled, with its surface at the entity's height.
	struct ChamberWater
	{
		float Depth = 60.0f;
	};

	// What makes a scene the endless chambers.
	struct EndlessChambers
	{
		std::uint32_t Seed = 0; // 0: others each time.
		std::uint32_t Difficulty = 0; // Of the first; each one after it is a step harder.
		bool SmallFirst = false;
	};

	void RegisterChamberTypes(Engine::TypeRegistry& types);

	// The scene that was played last, as it was then: in the editor it may not be saved.
	void SetPlayedScene(std::shared_ptr<const Engine::SceneDocument> document);

	// That one if it has such a component, else the file. Null if it cannot be read either.
	std::shared_ptr<const Engine::SceneDocument> GetPlayedScene(
		const Engine::ProjectFiles* files, const char* component, const std::string& otherwise);

} // namespace Portals
