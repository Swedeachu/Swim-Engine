cmake_minimum_required(VERSION 3.25)
project(RacingTools LANGUAGES CXX)

if(NOT COMMAND swim_add_plugin) # Not built together with the project's code.
	include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
	find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}")
endif()

file(GLOB_RECURSE PLUGIN_SOURCES CONFIGURE_DEPENDS Source/*.cpp Source/*.h)
set(PROJECT_FOLDER "${CMAKE_CURRENT_SOURCE_DIR}/../..")
file(GLOB GENERATORS CONFIGURE_DEPENDS "${PROJECT_FOLDER}/Tools/Bake/Generators/*.cpp")
swim_add_plugin(RacingTools SOURCES ${PLUGIN_SOURCES} ${GENERATORS})
target_include_directories(RacingTools PRIVATE "${PROJECT_FOLDER}")
