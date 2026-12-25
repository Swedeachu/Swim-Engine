#pragma once

#include <string>
#include <vector>

namespace Swim::Commands
{
	class CommandRegistry;
}

namespace Engine
{

	class LoadingScreen;
	class SceneSystem;
	class TypeRegistry;

	// Puts what a game's code registered beside its types (scenes that are code, console commands,
	// what stops it) to use in the program that runs it, and takes it out again: the editor does so
	// each time the code was built. Main thread. Withdraw it from SwimEngine::SetGameEnd
	// at the latest: after that there is nothing to withdraw it from.
	class GameCode
	{

	  public:

		~GameCode() { Withdraw(); }

		// Throws when a name is taken; what was added until then is withdrawn.
		void Publish(const TypeRegistry& types, SceneSystem& scenes, Swim::Commands::CommandRegistry& commands, LoadingScreen* loading);

		// None of its scenes may be the active one. Settings the player changed are kept, for the
		// code that is published next and for the settings file.
		void Withdraw();

		// Runs what the game registered with TypeRegistry::AtEnd: Play was stopped, the program ends.
		void End(bool forGood = false);

		bool HasScenes() const { return !names.empty(); }

	  private:

		const TypeRegistry* types = nullptr;
		SceneSystem* scenes = nullptr;
		Swim::Commands::CommandRegistry* commands = nullptr;
		LoadingScreen* loading = nullptr;
		std::vector<std::string> names;	  // Of scenes.
		std::vector<std::string> entries; // Commands and variables.

	};

} // namespace Engine
