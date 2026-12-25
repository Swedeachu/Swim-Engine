cmake_minimum_required(VERSION 3.25)
project(PathTracingLab LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

swim_add_game(PathTracingLab SOURCES
	Source/LabControls.cpp
	Source/LabControls.h
)
swim_add_game_tests(PathTracingLab SOURCES Tests/PathTracingLabTests.cpp)
