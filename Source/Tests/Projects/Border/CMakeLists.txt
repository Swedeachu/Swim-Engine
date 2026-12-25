cmake_minimum_required(VERSION 3.25)
project(Border LANGUAGES CXX)

if(NOT COMMAND swim_add_game) # Not part of the engine's own build.
	find_package(SwimEngine REQUIRED)
endif()

swim_add_game(Border SOURCES
	Source/Border.cpp
)
