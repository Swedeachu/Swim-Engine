#pragma once

#include "Engine/IO/Pack.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"
#include "Engine/Systems/SceneFile/SceneStreamer.h"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace SwimPlayer
{

	// What all scenes of a game share.
	struct Game
	{
		std::shared_ptr<const Engine::ProjectFiles> Files; // Its pack, or a project's folder (--project).

		// A scene file as an export would have it.
		std::optional<std::vector<std::byte>> ReadScene(const std::string& path) const;

		Engine::TypeRegistry Types;
		Engine::SceneContent Content{ Types };
	};

	// A scene file of the game, running. Its name is its path in the project, so game
	// code goes to another one with the engine command "scene Scenes/Two.swimscene" (or "load",
	// behind the loading screen). Large scenes are streamed around the camera.
	class PlayerScene : public Engine::Scene
	{

	  public:

		// `focus`: where the scene is loaded first, before there is a camera.
		PlayerScene(const std::string& name, Game& game, const glm::vec3& focus) : Scene(name), path(name), game(game), focus(focus) {}

		int Init() override;

		void Update(double deltaSeconds) override;

		int Exit() override;

	  private:

		void UpdateBuilders(double dt);

		std::string path;
		Game& game;
		glm::vec3 focus;
		std::unique_ptr<Engine::SceneSpawner> spawner;
		std::unique_ptr<Engine::SceneStreamer> streamer;
		std::vector<std::unique_ptr<Engine::SceneBuilder>> builders;
		std::optional<Engine::SceneDocument> document; // For them.
		Engine::SceneLook look; // The next scene starts from what was there before this one.
		std::string reported;

	};

} // namespace SwimPlayer
