cmake_minimum_required(VERSION 3.25)
project(Sandbox LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/.swim/Engine.cmake" OPTIONAL) # Written by the editor: where the engine is.
find_package(SwimEngine REQUIRED HINTS "$ENV{SWIM_ENGINE_SDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows-release/Sdk")

swim_add_game(Sandbox SOURCES
	Source/Behaviors/BallShooter.cpp
	Source/Behaviors/BallShooter.h
	Source/Behaviors/BlackHole.cpp
	Source/Behaviors/BlackHole.h
	Source/Behaviors/LightSwarm.cpp
	Source/Behaviors/LightSwarm.h
	Source/Behaviors/Motion.cpp
	Source/Behaviors/Motion.h
	Source/Behaviors/ReflectionLabFloor.cpp
	Source/Behaviors/ReflectionLabFloor.h
	Source/Behaviors/SoundZone.cpp
	Source/Behaviors/SoundZone.h
	Source/Behaviors/TentacleAnimator.cpp
	Source/Behaviors/TentacleAnimator.h
	Source/Director.cpp
	Source/Director.h
	Source/DirectorCommands.cpp
	Source/DirectorSounds.cpp
	Source/DirectorSpawning.cpp
	Source/Features/BoxField.cpp
	Source/Features/BoxField.h
	Source/Features/CullDemo.cpp
	Source/Features/CullDemo.h
	Source/Features/WaterDemo.cpp
	Source/Features/WaterDemo.h
	Source/Sandbox.cpp
	Source/SandboxTags.h
	Source/Scenes/ProfileTerrain.cpp
	Source/Scenes/ProfileTerrain.h
	Source/Ui/SandboxHud.cpp
	Source/Ui/SandboxHud.h
	Source/Ui/SandboxHudShared.h
	Source/Ui/SandboxHudTabs.cpp
	Source/Ui/UiShowcase.cpp
	Source/Ui/UiShowcase.h
)
swim_add_game_shader(Sandbox BoxFieldGenerate SOURCE Shaders/BoxFieldCompute.slang DEFINES BOX_GENERATE=1)
swim_add_game_shader(Sandbox BoxFieldReset SOURCE Shaders/BoxFieldCompute.slang DEFINES BOX_RESET=1)
swim_add_game_shader(Sandbox BoxFieldCull SOURCE Shaders/BoxFieldCompute.slang)
swim_add_game_shader(Sandbox BoxFieldLateCull SOURCE Shaders/BoxFieldCompute.slang DEFINES BOX_LATE=1)
swim_add_game_shader(Sandbox BoxField SOURCE Shaders/BoxField.slang)
swim_add_game_shader(Sandbox BoxFieldDepth SOURCE Shaders/BoxField.slang DEFINES BOX_DEPTH_ONLY=1)
swim_add_game_shader(Sandbox BoxFieldShadow SOURCE Shaders/BoxField.slang DEFINES BOX_SHADOW=1)
swim_add_game_shader(Sandbox WaterDemo SOURCE Shaders/WaterDemo.slang)
swim_add_game_shader(Sandbox CullDemo SOURCE Shaders/CullDemo.slang)
swim_add_game_shader(Sandbox CullDemoDepth SOURCE Shaders/CullDemo.slang DEFINES CULL_DEMO_DEPTH=1)
swim_add_game_shader(Sandbox CullDemoShadow SOURCE Shaders/CullDemo.slang DEFINES CULL_DEMO_SHADOW=1)
swim_add_game_shader(Sandbox CullDemoXray SOURCE Shaders/CullDemo.slang DEFINES CULL_DEMO_XRAY=1)
swim_add_game_tests(Sandbox SOURCES Tests/SandboxTests.cpp)

# Assets that code works out (docs/Baking.md): Build > Make Assets in the editor. Not in the game.
swim_add_game_baker(Sandbox SOURCES Tools/Bake/Main.cpp)
