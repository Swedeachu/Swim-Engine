cmake_minimum_required(VERSION 3.25)
project(MarbleRun LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

swim_add_game(MarbleRun SOURCES
	Source/MarbleRun.cpp
	Source/MarbleRun.h
	Source/RingGlow.cpp
	Source/RingGlow.h
)
swim_add_game_shader(MarbleRun RingGlow SOURCE Shaders/RingGlow.slang)
swim_add_game_tests(MarbleRun SOURCES Tests/MarbleRunTests.cpp)
