cmake_minimum_required(VERSION 3.25)
project(Portals LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

# Source/Chambers is what chambers are made of and how they are designed, Scenes the game itself.
file(GLOB_RECURSE PORTALS_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
swim_add_game(Portals SOURCES ${PORTALS_SOURCES})
swim_add_game_tests(Portals SOURCES Tests/PortalsTests.cpp)

# Assets that code works out (docs/Baking.md): Build > Make Assets in the editor. Not in the game.
file(GLOB PORTALS_BAKE CONFIGURE_DEPENDS Tools/Bake/*.cpp Tools/Bake/*.h)
swim_add_game_baker(Portals SOURCES ${PORTALS_BAKE})
