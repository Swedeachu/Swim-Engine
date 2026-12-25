#pragma once

#include "Engine/Platform/DynamicLibrary.h"
#include "Engine/Systems/Project/GameModule.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

// The program's side of game modules: the editor and the player are built with this folder and
// export the engine to the modules they load (docs/Editor.md, "Game code").
namespace SwimHost
{

	// SWIM_ENGINE_ID of this program.
	const char* GetEngineId();

	std::string GetModuleFileName(const std::string& game); // "MyGame.dll"

	// Why a module does not fit this program, in words for the person who built it; "" when it does.
	std::string CheckModule(const Engine::SwimModuleInfo* info, const std::string& game, const std::string& engineId);

	// Checks a module with `check` (of which nothing has run then), starts it and leaves it loaded
	// for good (see GameModuleLoader::Load). Null: `error` says why.
	Swim::Platform::DynamicLibrary* LoadModule(const std::filesystem::path& file, const std::filesystem::path& copies,
		const std::function<std::string(const Engine::SwimModuleInfo*)>& check, std::string& error);

	class GameModuleLoader
	{

	  public:

		// Checks the module, then starts it. What is loaded stays loaded until the program ends,
		// also after a newer one took its place: a stray pointer into old code (a callback
		// somewhere, the pool of a component type) then still points at code.
		//
		// `copies`: a folder to load a copy from, so that the file itself can be written by the
		// next build. Empty: loads the file.
		bool Load(const std::filesystem::path& file, const std::string& game, const std::filesystem::path& copies, std::string& error);

		// Of the module loaded last. Everything it registers belongs to the module's name.
		void Register(Engine::TypeRegistry& types, const std::string& game) const;

		bool IsLoaded() const { return registerTypes != nullptr; }

		void Forget() { registerTypes = nullptr; }

		Engine::GameModuleRegister GetCurrent() const { return registerTypes; }

		void SetCurrent(Engine::GameModuleRegister value) { registerTypes = value; } // Back to an earlier one.

	  private:

		Engine::GameModuleRegister registerTypes = nullptr;

	};

	// Deletes copies that earlier runs left behind (they cannot be deleted while loaded).
	void RemoveOldCopies(const std::filesystem::path& copies);

} // namespace SwimHost
