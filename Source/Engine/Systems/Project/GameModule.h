#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <cstddef>
#include <cstdint>
#include <iosfwd>

// The one way a game's C++ meets the engine: a function that registers its behaviours,
// components and settings. A game project defines it once,
//
//   SWIM_GAME(MyGame)
//   {
//       types.Behavior<Ball>("Ball").Field("Force", &Ball::Force);
//   }
//
// and names it as "Module" in its project file. cmake/SwimGame.cmake (swim_add_game) builds
// the project's Source folder into a library for the editor, and into one program with the engine
// for an export.
//
// Source/Sdk/ModuleEntry.cpp (the library) and ProgramEntry.cpp (the exported game) find the one
// game they are built with by these.
#define SWIM_GAME(Name)                                                                                                                    \
	extern "C" void SwimGame_##Name(Engine::TypeRegistry& types);                                                                          \
	extern "C" const char* SwimGameName()                                                                                                  \
	{                                                                                                                                      \
		return #Name;                                                                                                                      \
	}                                                                                                                                      \
	extern "C" void SwimGameRegister(Engine::TypeRegistry& types)                                                                          \
	{                                                                                                                                      \
		SwimGame_##Name(types);                                                                                                            \
	}                                                                                                                                      \
	extern "C" void SwimGame_##Name([[maybe_unused]] Engine::TypeRegistry& types)

namespace Engine
{

	// --- The border between a program and a game module (docs/Editor.md, "Game code").
	//
	// SwimModuleQuery is asked before anything else in the module runs. It and this struct are plain C
	// and never change shape: whatever else differs, a program can say what is wrong.

	inline constexpr std::uint32_t GameModuleMagic = 0x4D495753; // "SWIM"
	inline constexpr std::uint32_t EditorPluginMagic = 0x50495753; // "SWIP": Editor/Plugin/EditorPlugin.h.
	inline constexpr std::uint32_t GameModuleVersion = 1;		 // Of the border itself.

	extern "C" struct SwimModuleInfo
	{
		std::uint32_t Magic;
		std::uint32_t Version;
		const char* EngineId; // SWIM_ENGINE_ID: the engine's headers and how they were compiled.
		const char* Compiler;
		const char* Game;	  // The name given to SWIM_GAME, or SWIM_PLUGIN.
	};

	// What the program lends a module: a module has a C++ runtime of its own.
	struct GameModuleHost
	{
		std::streambuf* Out = nullptr;
		std::streambuf* Error = nullptr;
	};

	using GameModuleQuery = const SwimModuleInfo* (*)();
	// Null when it is ready, or the function of the engine this program does not have.
	using GameModuleStart = const char* (*)(const GameModuleHost* host);
	using GameModuleRegister = void (*)(TypeRegistry* types);

	// The game that is linked into this program (an exported one); null in Swim Player itself.
	extern "C" const SwimModuleInfo* SwimLinkedGame();
	extern "C" void SwimLinkedGameRegister(TypeRegistry* types);

} // namespace Engine
