cmake_minimum_required(VERSION 3.25)
project(SuperStrikers LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

# Source/Sim is the football, without a picture; Art, Play and Ui what is seen; Scenes the screens.
file(GLOB_RECURSE STRIKERS_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
swim_add_game(SuperStrikers SOURCES ${STRIKERS_SOURCES})

file(GLOB STRIKERS_TESTS CONFIGURE_DEPENDS Tests/*.cpp)
swim_add_game_tests(SuperStrikers SOURCES ${STRIKERS_TESTS})

# Makes the models, materials and pictures in Assets that code works out (docs/Baking.md of the engine).
file(GLOB STRIKERS_BAKER CONFIGURE_DEPENDS Tools/Bake/*.cpp Tools/Bake/*.h)
swim_add_game_baker(SuperStrikers SOURCES ${STRIKERS_BAKER})
