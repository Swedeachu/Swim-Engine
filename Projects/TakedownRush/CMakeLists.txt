cmake_minimum_required(VERSION 3.25)
project(TakedownRush LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

# Source/Racing is the race, Source/Scenes its screens.
file(GLOB_RECURSE TAKEDOWN_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
swim_add_game(TakedownRush SOURCES ${TAKEDOWN_SOURCES})

# What works out the shapes and pictures of the assets: in the baker, and in the tools and tests that
# look at them, never in the game.
file(GLOB TAKEDOWN_GENERATORS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Tools/Bake/Generators/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Tools/Bake/Generators/*.h")

file(GLOB TAKEDOWN_TESTS CONFIGURE_DEPENDS Tests/*.cpp)
swim_add_game_tests(TakedownRush SOURCES ${TAKEDOWN_TESTS} ${TAKEDOWN_GENERATORS})

# Its command line and MCP server: the same functions as the editor plugin of that name.
swim_add_game_tool(TakedownRush TakedownRushTools SOURCES
	Tools/RacingTools/Main.cpp
	Tools/RacingTools/CourseJson.cpp
	Tools/RacingTools/CourseJson.h
	Tools/RacingTools/Dress.cpp
	Tools/RacingTools/Dress.h
	Plugins/RacingTools/Source/RacingTools.cpp
	Plugins/RacingTools/Source/RacingTools.h
	${TAKEDOWN_GENERATORS}
)

# Makes the assets that code works out: Build > Make Assets in the editor.
file(GLOB TAKEDOWN_BAKER CONFIGURE_DEPENDS Tools/Bake/*.cpp Tools/Bake/*.h)
swim_add_game_baker(TakedownRush SOURCES ${TAKEDOWN_BAKER} ${TAKEDOWN_GENERATORS})

# Simulates the fire of the boost meter, for Tools/Bake/Hud.cpp to colour: minutes of work, so its
# pictures are kept (Tools/BoostFire/Baked).
swim_add_game_tool(TakedownRush TakedownRushBoostFire SOURCES
	Tools/BoostFire/Main.cpp
	Tools/BoostFire/BoostFire.cpp
	Tools/BoostFire/BoostFire.h
)
