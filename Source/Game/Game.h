#pragma once

namespace Engine
{

	class SceneSystem;

}

namespace Swim::Commands
{

	class CommandRegistry;

}

namespace Game
{

	// Registers the demo scenes and behaviour types and makes the main menu the
	// startup scene (unless --scene chose another).
	void Register(Engine::SceneSystem& scenes);

	// The games' console commands and variables (before --exec and the user config run).
	void RegisterCommands(Swim::Commands::CommandRegistry& commands);

	// Before main returns: ends what the games still make in the background.
	void Shutdown();

} // namespace Game
