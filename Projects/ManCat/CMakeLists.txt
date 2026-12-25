cmake_minimum_required(VERSION 3.25)
project(ManCat LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

# Source/City is Port Feline and its weather, Cast who is in it, Play the game, Scenes the screens.
file(GLOB_RECURSE MANCAT_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
swim_add_game(ManCat SOURCES ${MANCAT_SOURCES})
swim_add_game_tests(ManCat SOURCES Tests/ManCatTests.cpp)

# Assets that code works out (docs/Baking.md): Build > Make Assets in the editor. Not in the game.
file(GLOB MANCAT_BAKE CONFIGURE_DEPENDS Tools/Bake/*.cpp Tools/Bake/*.h)
swim_add_game_baker(ManCat SOURCES ${MANCAT_BAKE})
