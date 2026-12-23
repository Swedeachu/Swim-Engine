cmake_minimum_required(VERSION 3.25)

if(POLICY CMP0091)
	cmake_policy(SET CMP0091 NEW)
endif()

if(POLICY CMP0141)
	cmake_policy(SET CMP0141 NEW)
endif()

# Every supported Swim workflow performs an explicit CMake configure immediately
# before compiling, so automatic regeneration is disabled for both generators.
#
# Ninja: third-party CPM glob-watch rules can otherwise trap the build in a
# perpetual VerifyGlobs -> RERUN_CMAKE cycle.
#
# Visual Studio: CMake attaches a `--check-stamp-file` custom build to *every*
# generated project. MSBuild builds projects in parallel, so a stale stamp makes
# N projects launch N concurrent configures of the same binary directory. That is
# never safe: they race on generated files and on the shared CPM dependency
# caches, which surfaces as `could not lock config file .git/config`, spurious
# `configure_file` failures, and an MSB8066 cascade that leaves libraries unbuilt.
#
# New/renamed sources and CMake edits are picked up by the explicit configure at
# the start of every clean/soft build, both of which also refresh the Visual
# Studio solution. After editing CMake files, re-run a build script (or
# `cmake --preset windows-vs`) rather than relying on the IDE to regenerate.
#
# When the engine is embedded with add_subdirectory(), the top project owns the
# generator policy, the C runtime and the debug ABI below; the engine inherits them.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	if(CMAKE_GENERATOR MATCHES "^Ninja" OR CMAKE_GENERATOR MATCHES "^Visual Studio ")
		set(CMAKE_SUPPRESS_REGENERATION ON CACHE BOOL
			"Swim build scripts configure explicitly; suppress automatic CMake regeneration" FORCE)
	endif()

	# The legacy x64 project used /MT in both Debug and Release. Set this before
	# project()/dependencies so every CMake-built static dependency shares the ABI.
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
	set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
		"$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>"
	)
endif()

project(SwimEngine C CXX)

# Engine helper functions (shader compilation, runtime shader deployment) resolve
# engine files through these, so they also work when called from an embedding project.
set(SWIM_ENGINE_SOURCE_DIR "${PROJECT_SOURCE_DIR}" CACHE INTERNAL "Swim Engine source root")
set(SWIM_ENGINE_BINARY_DIR "${PROJECT_BINARY_DIR}" CACHE INTERNAL "Swim Engine binary root")

include(cmake/SolutionLayout.cmake)
include(cmake/Formatting.cmake)
include(cmake/Tests.cmake)
include(cmake/ArchiveBoundary.cmake)

option(SWIM_WARNINGS_AS_ERRORS "Treat Swim Engine warnings as errors" OFF)
set(SWIM_DEV_AUDIO_ROOT "" CACHE PATH "Development sound folder, mounted read-only as devaudio:/ (written to DevPaths.cfg)")
option(SWIM_ENABLE_PCH "Use Swim Engine's existing PCH.h" ON)
option(SWIM_OFFLINE_DEPENDENCY_STUBS "Configure without downloading dependencies (build-layout verification only)" OFF)

# Keep fetched third-party source trees outside individual build presets so a
# soft rebuild can reuse exactly the dependency revisions already downloaded.
# The clean-build scripts remove this directory deliberately before configuring.
if(NOT DEFINED CPM_SOURCE_CACHE OR CPM_SOURCE_CACHE STREQUAL "")
	set(CPM_SOURCE_CACHE "${PROJECT_SOURCE_DIR}/.cache/cpm" CACHE PATH
		"Shared source cache for CPM-managed Swim Engine dependencies")
endif()
set(CPM_USE_NAMED_CACHE_DIRECTORIES ON CACHE BOOL
	"Keep CPM dependency cache directories human-readable" FORCE)

# The engine runtime is the static library Swim::Engine (Source/Engine); the sandbox
# game (Source/Game + main.cpp) is the SwimEngine executable that links it. Phase 23 made
# both cross-platform: they render only through the modern RHI (Vulkan) and build on
# Windows and Linux. Turn SWIM_BUILD_ENGINE off for foundation-only configures (module
# tests without the runtime). The sandbox, examples and tests default on only when the
# engine is the top project.
option(SWIM_BUILD_ENGINE "Build the Swim::Engine runtime library (Source/Engine)" ON)
option(SWIM_BUILD_SANDBOX "Build the SwimEngine sandbox executable (Source/Game)" ${PROJECT_IS_TOP_LEVEL})
if(WIN32 AND MSVC)
	set(SWIM_ENABLE_PHYSX_BACKEND_DEFAULT ON)
else()
	set(SWIM_ENABLE_PHYSX_BACKEND_DEFAULT OFF)
endif()
option(SWIM_ENABLE_PHYSX_BACKEND "Compile the PhysX physics backend" ${SWIM_ENABLE_PHYSX_BACKEND_DEFAULT})
option(SWIM_ENABLE_JOLT_BACKEND "Compile the Jolt physics backend" ON)
option(SWIM_BUILD_PLATFORM_EXAMPLE "Build the cross-platform HelloWindow platform smoke test" ${PROJECT_IS_TOP_LEVEL})
option(SWIM_BUILD_FOUNDATION_TESTS "Build platform/input foundation tests" ${PROJECT_IS_TOP_LEVEL})
option(SWIM_BUILD_ASSET_COMPILER "Build offline asset compiler/import modules" ON)
option(SWIM_BUILD_SHADER_COMPILER "Build Slang shader compiler/reflection tooling" ON)
# Optional engine modules. An application that embeds the engine turns on the ones it uses
# (set them before add_subdirectory); the engine's own build (sandbox, tests) has them all.
option(SWIM_WITH_REPLAY_EDITOR "Replay recording, playback, editing and its edit tools (Systems/Replay)" ${PROJECT_IS_TOP_LEVEL})
option(SWIM_WITH_VIDEO_EXPORT "Offline video export and its encoders, FFmpeg included (Systems/Video; needs the replay editor)" ${PROJECT_IS_TOP_LEVEL})
option(SWIM_WITH_SHADER_LAB "User shaders compiled while running (Systems/ShaderLab; needs the replay editor)" ${PROJECT_IS_TOP_LEVEL})
option(SWIM_WITH_TOOL_TRANSPORT "The tool server's loopback HTTP transport (Systems/Tooling/Runtime; sockets)" ${PROJECT_IS_TOP_LEVEL})
if((SWIM_WITH_VIDEO_EXPORT OR SWIM_WITH_SHADER_LAB) AND NOT SWIM_WITH_REPLAY_EDITOR)
	message(STATUS "SWIM_WITH_VIDEO_EXPORT and SWIM_WITH_SHADER_LAB need the replay editor: SWIM_WITH_REPLAY_EDITOR is on")
	set(SWIM_WITH_REPLAY_EDITOR ON CACHE BOOL "Replay recording, playback, editing and its edit tools (Systems/Replay)" FORCE)
endif()
# GPU profilers (Nsight Graphics and similar) map hotspots to .slang lines only when the
# SPIR-V carries NonSemantic.Shader.DebugInfo with the source embedded. Optimisation stays
# on. Default from the SWIM_SHADER_DEBUG_INFO environment variable at configure time.
if(DEFINED ENV{SWIM_SHADER_DEBUG_INFO} AND NOT "$ENV{SWIM_SHADER_DEBUG_INFO}" STREQUAL "0")
	set(SWIM_SHADER_DEBUG_INFO_DEFAULT ON)
else()
	set(SWIM_SHADER_DEBUG_INFO_DEFAULT OFF)
endif()
option(SWIM_SHADER_DEBUG_INFO "Compile SPIR-V shaders with source-level debug info for GPU profilers" ${SWIM_SHADER_DEBUG_INFO_DEFAULT})
option(SWIM_ENABLE_VULKAN_RHI "Compile the modern Vulkan RHI backend" ON)
option(SWIM_ENABLE_D3D12_RHI "Compile the Direct3D 12 RHI backend (Windows; selected with --rhi=d3d12)" ON)
set(SWIM_SLANG_DXIL_PROFILE "sm_6_8" CACHE STRING
	"Shader model of the DXIL shaders; below sm_6_8 the draw base comes from root constants")

# DXIL is compiled by Slang through a pinned DXC (cmake/DxcDependencies.cmake).
include(cmake/DxcDependencies.cmake)
# Shipping builds run from their own folder on any machine: no development paths (the
# repository's Assets/, DevPaths.cfg, the build's shader folder), assets deployed beside the
# executable, runtime shaders compiled into the engine library.
option(SWIM_SHIPPING "Shipping build: no development paths, deployed assets, embedded runtime shaders" OFF)
option(SWIM_ENABLE_DEV_ASSET_AUTOCOOK "Scan/cook loose source assets at engine startup (development only)" ON)
option(SWIM_DEPLOY_ASSETS "Copy the engine Assets/ next to each engine executable after each build (packaged runs); development builds read the repository's Assets/ directly" OFF)
option(SWIM_DEPLOY_SHADER_COMPILER "With SWIM_DEPLOY_ASSETS, copy the pinned slangc and DXC into ShaderCompiler/ beside each engine executable (the shader lab in packaged runs)" ON)
option(SWIM_EMBED_RUNTIME_SHADERS "Compile the runtime shader set into the engine library as a pack (cmake/Packs.cmake)" ${SWIM_SHIPPING})
set(SWIM_SHADER_PACK_BACKENDS "spirv;dxil" CACHE STRING "Shader bytecode packed for these backends: spirv, dxil, metal (reserved)")
if(SWIM_SHIPPING)
	set(SWIM_ENABLE_DEV_ASSET_AUTOCOOK OFF)
	set(SWIM_DEPLOY_ASSETS ON)
	set(SWIM_EMBED_RUNTIME_SHADERS ON)
endif()

if(SWIM_BUILD_ENGINE AND NOT SWIM_ENABLE_PHYSX_BACKEND AND NOT SWIM_ENABLE_JOLT_BACKEND)
	message(FATAL_ERROR
		"The SwimEngine executable requires at least one compiled physics backend. "
		"Enable SWIM_ENABLE_PHYSX_BACKEND and/or SWIM_ENABLE_JOLT_BACKEND."
	)
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The old Debug x64 project intentionally combined debug code generation with
# release-style MSVC CRT/STL ABI settings. Apply those ABI switches to CMake
# dependencies too, otherwise a Debug-built C++ static library can emit
# _ITERATOR_DEBUG_LEVEL=2 mismatch records while Swim Engine expects 0.
if(MSVC AND PROJECT_IS_TOP_LEVEL)
	add_compile_definitions(
		$<$<CONFIG:Debug>:NDEBUG>
		$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANGUAGE:CXX>>:_ITERATOR_DEBUG_LEVEL=0>
	)
	add_compile_options(
		"$<$<CONFIG:Debug>:/U_DEBUG>"
	)
endif()

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	include(cmake/get_cpm.cmake)
endif()

set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/GLM")
include(cmake/MathDependencies.cmake)
set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
unset(SWIM_SAVED_CMAKE_FOLDER)

set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/mimalloc")
include(cmake/MemoryDependencies.cmake)
set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
unset(SWIM_SAVED_CMAKE_FOLDER)

set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/enkiTS")
include(cmake/JobDependencies.cmake)
set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
unset(SWIM_SAVED_CMAKE_FOLDER)

include(cmake/AudioDependencies.cmake)
# NVIDIA driver profile (optional, cmake/NvapiDependencies.cmake).
include(cmake/NvapiDependencies.cmake)
if(SWIM_WITH_VIDEO_EXPORT)
	include(cmake/VideoDependencies.cmake)
else()
	set(SWIM_FFMPEG_AVAILABLE OFF)
	set(SWIM_MEDIA_FOUNDATION_AVAILABLE OFF)
endif()

set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/SDL3")
include(cmake/PlatformDependencies.cmake)
set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
unset(SWIM_SAVED_CMAKE_FOLDER)

# FreeType, HarfBuzz and msdfgen for runtime text (Phase 20, item 79). They stay
# private to the text/UI module behind Swim::TextDependencies.
set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/Text")
include(cmake/TextDependencies.cmake)
set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
unset(SWIM_SAVED_CMAKE_FOLDER)

# Build scripts always run an explicit configure before compiling. Keep source
# discovery configure-time only instead of using CONFIGURE_DEPENDS: the latter
# adds Ninja VerifyGlobs manifest edges, which can participate in a perpetual
# RERUN_CMAKE cycle when the same dependency cache is also configured by the
# Visual Studio solution tree. New files are still discovered on every normal
# clean/soft build because both workflows configure first.
# --- Engine module source discovery -----------------------------------------
#
# These used to each be their own add_library(...) target, which is what made
# every one of them a separate Visual Studio project under "Engine Modules".
# They are still discovered here, at the same points in the configure, with
# the same glob patterns and the same third-party dependency setup -- but the
# .cpp/.h lists below are only ever *compiled* as part of a real final binary
# (SwimEngine, SwimTests, an example, or a Tools target). A module's source
# list is a build-graph concept now, not a build-graph *target*. See
# docs/VisualStudioProjectStructure.md and architecture plan §0.2/§4.3 for the
# full rationale and the resulting Visual Studio layout.
#
# Two rules keep this safe:
#  1. Every consumer binary compiles a given module's sources at most once.
#     Where more than one thing in the same binary would otherwise want a
#     module (SwimTests linking both SwimAssetCompiler and needing Assets
#     directly, for example), exactly one of them actually compiles the
#     module and the other gets it by linking that one.
#  2. A module's own third-party PRIVATE dependency (SDL3 for Platform,
#     mimalloc for Memory, enkiTS for Jobs, Jolt/PhysX/volk/vk-bootstrap/VMA
#     for their respective backends) moves onto whichever target now compiles
#     that module's sources, exactly mirroring what the module's own
#     target_link_libraries() used to declare.
file(GLOB_RECURSE SWIM_PLATFORM_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Platform/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Platform/*.h
)

# In-process commands are independent of platform input, file IO, and Machine.
set(SWIM_COMMANDS_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Commands/CommandRegistry.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Commands/CommandRegistry.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Commands/ConsoleVariable.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Commands/ConsoleVariable.cpp
)

file(GLOB_RECURSE SWIM_INPUT_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Input/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Input/*.h
)

file(GLOB_RECURSE SWIM_MEMORY_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Memory/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Memory/*.h
)

file(GLOB_RECURSE SWIM_ASSET_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Assets/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Assets/*.h
)

# Source-format importers are tooling dependencies, not runtime asset
# dependencies. Keep fastgltf and its parser dependency on this side of the
# boundary so shipping/runtime targets do not inherit importer object graphs.
if(SWIM_BUILD_ASSET_COMPILER)
	set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
	set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/Asset Compiler")
	include(cmake/AssetCompilerDependencies.cmake)
	set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
	unset(SWIM_SAVED_CMAKE_FOLDER)
endif()

if(SWIM_BUILD_ASSET_COMPILER AND SWIM_ASSET_COMPILER_DEPENDENCIES_AVAILABLE)
	file(GLOB_RECURSE SWIM_ASSET_COMPILER_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Tools/AssetCompiler/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Tools/AssetCompiler/*.h
	)

	# The asset compiler is one module with two build outputs: a library every
	# consumer links, and the thin standalone cooker front end under Cli/. Only
	# the front end owns a main(), so it must stay out of the library archive.
	set(SWIM_ASSET_COOKER_SOURCES ${PROJECT_SOURCE_DIR}/Source/Tools/AssetCompiler/Cli/AssetCookerMain.cpp)
	list(FILTER SWIM_ASSET_COMPILER_SOURCES EXCLUDE REGEX "/Source/Tools/AssetCompiler/Cli/")

	# SwimAssets is no longer its own target (see "Engine module source
	# discovery" above), so the compiler embeds the runtime asset module's
	# sources directly: SwimAssetCompiler is the only Tools-side consumer of
	# Assets, so this is the one place that compiles them, and every other
	# consumer (SwimTests, SwimEngine) either gets Assets the same way or
	# gets it by linking Swim::AssetCompiler -- never both, to avoid a
	# duplicate-symbol link error within the same binary.
	add_library(SwimAssetCompiler STATIC ${SWIM_ASSET_COMPILER_SOURCES} ${SWIM_ASSET_SOURCES})
	add_library(Swim::AssetCompiler ALIAS SwimAssetCompiler)
	target_include_directories(SwimAssetCompiler PUBLIC ${PROJECT_SOURCE_DIR}/Source)
	target_link_libraries(SwimAssetCompiler PRIVATE Swim::AssetCompilerDependencies)
	target_compile_features(SwimAssetCompiler PUBLIC cxx_std_20)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES ${SWIM_ASSET_COMPILER_SOURCES} ${SWIM_ASSET_SOURCES})
	swim_set_solution_folder(SwimAssetCompiler "${SWIM_SOLUTION_FOLDER_TOOLS}")

	if(MSVC)
		target_compile_options(SwimAssetCompiler PRIVATE /utf-8 /W3 /permissive-)
	else()
		target_compile_options(SwimAssetCompiler PRIVATE -Wall -Wextra -Wpedantic)
	endif()

	add_executable(SwimAssetCooker ${SWIM_ASSET_COOKER_SOURCES})
	target_link_libraries(SwimAssetCooker PRIVATE Swim::AssetCompiler)
	target_include_directories(SwimAssetCooker PRIVATE ${PROJECT_SOURCE_DIR}/Source)
	target_compile_features(SwimAssetCooker PRIVATE cxx_std_20)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES ${SWIM_ASSET_COOKER_SOURCES})
	swim_set_solution_folder(SwimAssetCooker "${SWIM_SOLUTION_FOLDER_TOOLS}")
endif()

# Slang is a build-only shader compiler dependency. The first-party tool target
# owns reflection parsing while deterministic CMake output rules own shader
# compilation; runtime renderer targets do not link Slang.
if(SWIM_BUILD_SHADER_COMPILER AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
	set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/Shader Compiler")
	include(cmake/ShaderCompilerDependencies.cmake)
	set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
	unset(SWIM_SAVED_CMAKE_FOLDER)
endif()

if(SWIM_BUILD_SHADER_COMPILER AND SWIM_SHADER_COMPILER_DEPENDENCIES_AVAILABLE)
	file(GLOB_RECURSE SWIM_SHADER_COMPILER_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Tools/ShaderCompiler/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Tools/ShaderCompiler/*.h
	)

	add_library(SwimShaderCompiler STATIC ${SWIM_SHADER_COMPILER_SOURCES})
	add_library(Swim::ShaderCompiler ALIAS SwimShaderCompiler)
	target_include_directories(SwimShaderCompiler PUBLIC ${PROJECT_SOURCE_DIR}/Source)
	# Swim::Rhi was a header-only interface target providing nothing beyond the
	# ${PROJECT_SOURCE_DIR}/Source include dir already set above, so it no longer
	# needs to exist as its own target (see "Engine module source discovery").
	target_link_libraries(SwimShaderCompiler PRIVATE simdjson::simdjson)
	target_compile_features(SwimShaderCompiler PUBLIC cxx_std_20)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES ${SWIM_SHADER_COMPILER_SOURCES})
	swim_set_solution_folder(SwimShaderCompiler "${SWIM_SOLUTION_FOLDER_TOOLS}")

	if(MSVC)
		target_compile_options(SwimShaderCompiler PRIVATE /utf-8 /W3 /permissive-)
	else()
		target_compile_options(SwimShaderCompiler PRIVATE -Wall -Wextra -Wpedantic)
	endif()

	include(cmake/SlangShaders.cmake)
	swim_add_slang_program(SwimBasicRaster
		SOURCE Source/Shaders/Slang/Basic/Basic.slang
		OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Generated/Shaders/Basic"
		PROFILE spirv_1_5
	)
	add_custom_target(SwimSlangReflectionSample
		DEPENDS "${SwimBasicRaster_SPIRV}" "${SwimBasicRaster_REFLECTION}"
		SOURCES Source/Shaders/Slang/Basic/Basic.slang
	)
	swim_set_solution_folder(SwimSlangReflectionSample "${SWIM_SOLUTION_FOLDER_TESTS}")
	set(SWIM_SLANG_SPIRV_SAMPLE "${SwimBasicRaster_SPIRV}" CACHE INTERNAL
		"Generated SPIR-V path for the Slang reflection sample" FORCE)
	set(SWIM_SLANG_REFLECTION_SAMPLE "${SwimBasicRaster_REFLECTION}" CACHE INTERNAL
		"Generated reflection path for the Slang reflection sample" FORCE)
endif()

# RHI smoke shaders use the same pinned Slang compiler and artifact path as engine shaders.
if(TARGET SwimSlangCompiler AND SWIM_ENABLE_VULKAN_RHI)
	include(cmake/SlangShaders.cmake)
	swim_add_slang_program(SwimRhiTriangle
		SOURCE Source/Shaders/Slang/RhiSmoke/Triangle.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiTexture
		SOURCE Source/Shaders/Slang/RhiSmoke/Texture.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiVertexInput
		SOURCE Source/Shaders/Slang/RhiSmoke/VertexInput.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiPushConstants
		SOURCE Source/Shaders/Slang/RhiSmoke/PushConstants.slang
	)
	swim_add_slang_program(SwimRhiCompute
		SOURCE Source/Shaders/Slang/RhiSmoke/Compute.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiStorageTexture
		SOURCE Source/Shaders/Slang/RhiSmoke/StorageTexture.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiScopedCompute
		SOURCE Source/Shaders/Slang/RhiSmoke/ScopedCompute.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiScopedGraphics
		SOURCE Source/Shaders/Slang/RhiSmoke/ScopedGraphics.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiDescriptorArrays
		SOURCE Source/Shaders/Slang/RhiSmoke/DescriptorArrays.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiSampledInteger
		SOURCE Source/Shaders/Slang/RhiSmoke/SampledInteger.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiSampledDimensions
		SOURCE Source/Shaders/Slang/RhiSmoke/SampledDimensions.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiSampledCubeArray
		SOURCE Source/Shaders/Slang/RhiSmoke/SampledDimensions.slang
		PROFILE spirv_1_5
		DEFINES SWIM_TEST_CUBE_ARRAY=1
	)
	swim_add_slang_program(SwimRhiNestedParameters
		SOURCE Source/Shaders/Slang/RhiSmoke/NestedParameters.slang
	)
	swim_add_slang_program(SwimRhiNestedGraphics
		SOURCE Source/Shaders/Slang/RhiSmoke/NestedGraphics.slang
	)
	swim_add_slang_program(SwimRhiDepthSampling
		SOURCE Source/Shaders/Slang/RhiSmoke/DepthSampling.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiBindless
		SOURCE Source/Shaders/Slang/RhiSmoke/Bindless.slang
		PROFILE spirv_1_5
	)
	swim_add_slang_program(SwimRhiGpuSceneProbe
		SOURCE Source/Shaders/Slang/RhiSmoke/GpuSceneProbe.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# The modern renderer's culling/draw-generation program (not yet loaded by the
	# engine runtime; the visibility smoke and layout tests consume it).
	swim_add_slang_program(SwimGpuVisibility
		RUNTIME_NAME GpuVisibility
		REQUIRED
		SOURCE Source/Shaders/Slang/GpuScene/GpuVisibility.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Reflection probe for the standard material's parameter record (item 58).
	swim_add_slang_program(SwimStandardMaterialProbe
		SOURCE Source/Shaders/Slang/Materials/StandardMaterialProbe.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Standard metallic-roughness material smokes (items 59-60).
	swim_add_slang_program(SwimRhiStandardPbrProbe
		SOURCE Source/Shaders/Slang/RhiSmoke/StandardPbrProbe.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimRhiStandardMaterialDraw
		SOURCE Source/Shaders/Slang/RhiSmoke/StandardMaterialDraw.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimHzbReduce
		RUNTIME_NAME HzbReduce
		REQUIRED
		SOURCE Source/Shaders/Slang/GpuScene/HzbReduce.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Environment / image-based lighting programs (item 61) and the PBR gallery (item 62).
	swim_add_slang_program(SwimEnvironmentSky
		RUNTIME_NAME EnvironmentSky
		REQUIRED
		SOURCE Source/Shaders/Slang/Environment/EnvironmentSky.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimEnvironmentDownsample
		RUNTIME_NAME EnvironmentDownsample
		REQUIRED
		SOURCE Source/Shaders/Slang/Environment/EnvironmentDownsample.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimEnvironmentPrefilter
		RUNTIME_NAME EnvironmentPrefilter
		REQUIRED
		SOURCE Source/Shaders/Slang/Environment/EnvironmentPrefilter.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimEnvironmentIrradiance
		RUNTIME_NAME EnvironmentIrradiance
		REQUIRED
		SOURCE Source/Shaders/Slang/Environment/EnvironmentIrradiance.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimEnvironmentBrdfLut
		RUNTIME_NAME EnvironmentBrdfLut
		REQUIRED
		SOURCE Source/Shaders/Slang/Environment/EnvironmentBrdfLut.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimRhiPbrGallery
		SOURCE Source/Shaders/Slang/RhiSmoke/PbrGallery.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# GPU light buffer probe (item 63): brute-force forward lighting over every light.
	swim_add_slang_program(SwimRhiGpuLightProbe
		SOURCE Source/Shaders/Slang/RhiSmoke/GpuLightProbe.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Clustered light assignment (items 64-65, 68) and its shading probe.
	swim_add_slang_program(SwimClusterLightCull
		RUNTIME_NAME ClusterLightCull
		REQUIRED
		SOURCE Source/Shaders/Slang/ClusteredLighting/ClusterLightCull.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimClusterBounds
		RUNTIME_NAME ClusterBounds
		REQUIRED
		SOURCE Source/Shaders/Slang/ClusteredLighting/ClusterBounds.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimClusterAssign
		RUNTIME_NAME ClusterAssign
		REQUIRED
		SOURCE Source/Shaders/Slang/ClusteredLighting/ClusterAssign.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimClusterScan
		RUNTIME_NAME ClusterScan
		REQUIRED
		SOURCE Source/Shaders/Slang/ClusteredLighting/ClusterScan.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimClusterHeatmap
		RUNTIME_NAME ClusterHeatmap
		SOURCE Source/Shaders/Slang/ClusteredLighting/ClusterHeatmap.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimRhiClusteredLightProbe
		SOURCE Source/Shaders/Slang/RhiSmoke/ClusteredLightProbe.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Clustered Forward+ (items 66-67): one source compiled as the opaque and the
	# transparent variant, plus the transparent back-to-front sort.
	swim_add_slang_program(SwimForwardOpaque
		RUNTIME_NAME ForwardOpaque
		REQUIRED
		SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimForwardTransparent
		RUNTIME_NAME ForwardTransparent
		REQUIRED
		SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES FORWARD_TRANSPARENT=1
	)
	# Depth prepass + the opaque colour pass that shades only the visible surface.
	# Built-in render features (Engine/Systems/Renderer/Features): each program is one
	# swim_add_runtime_shader call and is loaded by name through RenderFeatureContext.
	swim_add_runtime_shader(SunShaftsMask SOURCE Source/Shaders/Slang/Features/SunShafts.slang)
	swim_add_runtime_shader(SunShaftsComposite SOURCE Source/Shaders/Slang/Features/SunShafts.slang DEFINES SUN_SHAFTS_COMPOSITE=1)
	swim_add_runtime_shader(LensFlare SOURCE Source/Shaders/Slang/Features/LensFlare.slang)
	swim_add_runtime_shader(PortalSurface SOURCE Source/Shaders/Slang/Portals/PortalSurface.slang)
	# Hard light, fields, carrying beams, rays and dissolving things (Engine::EnergySurfaces).
	swim_add_runtime_shader(EnergySurface SOURCE Source/Shaders/Slang/Features/EnergySurface.slang)
	swim_add_runtime_shader(EnergyDissolve SOURCE Source/Shaders/Slang/Features/EnergySurface.slang DEFINES ENERGY_DISSOLVE=1)
	# Muddy water, and air that bends what is behind it (Engine::MurkSurfaces, Engine::AirWarps).
	swim_add_runtime_shader(MurkSurface SOURCE Source/Shaders/Slang/Features/Murk.slang)
	swim_add_runtime_shader(AirWarp SOURCE Source/Shaders/Slang/Features/AirWarp.slang)
	# Blobs of gel and the coat they leave (Engine::GelSurfaces).
	swim_add_runtime_shader(GelBlobs SOURCE Source/Shaders/Slang/Features/Gel.slang)
	swim_add_runtime_shader(GelSheets SOURCE Source/Shaders/Slang/Features/Gel.slang DEFINES GEL_SHEETS=1)
	swim_add_runtime_shader(VolumetricCloudsMarch SOURCE Source/Shaders/Slang/Features/VolumetricClouds.slang)
	swim_add_runtime_shader(VolumetricCloudsComposite SOURCE Source/Shaders/Slang/Features/VolumetricClouds.slang DEFINES CLOUDS_COMPOSITE=1)
	swim_add_runtime_shader(VolumetricCloudsBake SOURCE Source/Shaders/Slang/Features/VolumetricClouds.slang DEFINES CLOUDS_BAKE=1)
	swim_add_runtime_shader(VolumetricCloudsTemporal SOURCE Source/Shaders/Slang/Features/VolumetricClouds.slang DEFINES CLOUDS_TEMPORAL=1)
	# The camera (Engine::DepthOfField, Engine::CameraLens, Engine::FilmSensor, CameraLook presets).
	swim_add_runtime_shader(DepthOfFieldPrepare SOURCE Source/Shaders/Slang/Features/DepthOfField.slang DEFINES DOF_PREPARE=1)
	swim_add_runtime_shader(DepthOfFieldGather SOURCE Source/Shaders/Slang/Features/DepthOfField.slang DEFINES DOF_GATHER=1)
	swim_add_runtime_shader(DepthOfField SOURCE Source/Shaders/Slang/Features/DepthOfField.slang)
	swim_add_runtime_shader(CameraLensHalation SOURCE Source/Shaders/Slang/Features/CameraLens.slang DEFINES CAMERA_LENS_HALATION=1)
	swim_add_runtime_shader(CameraLens SOURCE Source/Shaders/Slang/Features/CameraLens.slang)
	swim_add_runtime_shader(FilmSensor SOURCE Source/Shaders/Slang/Features/FilmSensor.slang)
	swim_add_runtime_shader(GravitationalLensing SOURCE Source/Shaders/Slang/Features/GravitationalLensing.slang)
	swim_add_runtime_shader(Weather SOURCE Source/Shaders/Slang/Features/Weather.slang)
	# Water (Engine::OceanSimulation, Engine::OceanSurface, Engine::WaveWater, Engine::Underwater) and Engine::Lightning.
	swim_add_runtime_shader(OceanSpectrum SOURCE Source/Shaders/Slang/Water/OceanSimulation.slang DEFINES OCEAN_PASS=0)
	swim_add_runtime_shader(OceanFft SOURCE Source/Shaders/Slang/Water/OceanSimulation.slang DEFINES OCEAN_PASS=1)
	swim_add_runtime_shader(OceanAssemble SOURCE Source/Shaders/Slang/Water/OceanSimulation.slang DEFINES OCEAN_PASS=2)
	swim_add_runtime_shader(OceanSurface SOURCE Source/Shaders/Slang/Water/OceanSurface.slang)
	swim_add_runtime_shader(WaveWater SOURCE Source/Shaders/Slang/Water/WaveWater.slang)
	swim_add_runtime_shader(UnderwaterMedium SOURCE Source/Shaders/Slang/Water/Underwater.slang)
	swim_add_runtime_shader(UnderwaterLens SOURCE Source/Shaders/Slang/Water/Underwater.slang DEFINES UNDERWATER_LENS=1)
	swim_add_runtime_shader(Lightning SOURCE Source/Shaders/Slang/Features/Lightning.slang)
	# Human-scale electric arcs (Engine::ElectricArcs).
	swim_add_runtime_shader(ElectricArcs SOURCE Source/Shaders/Slang/Features/ElectricArcs.slang)
	# Fire, smoke, heat haze and molten surfaces (Engine::PyroVolumes, Engine::LavaSurface, Engine::BlockFire).
	swim_add_runtime_shader(PyroVolumes SOURCE Source/Shaders/Slang/Features/PyroVolumes.slang)
	swim_add_runtime_shader(LavaSurface SOURCE Source/Shaders/Slang/Features/LavaSurface.slang)
	swim_add_runtime_shader(BlockFire SOURCE Source/Shaders/Slang/Features/BlockFire.slang)
	swim_add_runtime_shader(BlockFireProcedural SOURCE Source/Shaders/Slang/Features/BlockFire.slang DEFINES BLOCK_FIRE_PROCEDURAL=1)
	swim_add_runtime_shader(BlockFireGlow SOURCE Source/Shaders/Slang/Features/BlockFire.slang DEFINES BLOCK_FIRE_GLOW=1)
	# Sun, moon and night sky (Engine::CelestialSky).
	swim_add_runtime_shader(CelestialSkyBake SOURCE Source/Shaders/Slang/Features/CelestialSky.slang DEFINES CELESTIAL_BAKE=1)
	swim_add_runtime_shader(CelestialSky SOURCE Source/Shaders/Slang/Features/CelestialSky.slang)
	# GPU culling of a feature's own draw list (Engine::IndirectCuller).
	swim_add_runtime_shader(IndirectCullReset SOURCE Source/Shaders/Slang/Features/IndirectCull.slang DEFINES CULL_RESET=1)
	swim_add_runtime_shader(IndirectCullEarly SOURCE Source/Shaders/Slang/Features/IndirectCull.slang)
	swim_add_runtime_shader(IndirectCullLate SOURCE Source/Shaders/Slang/Features/IndirectCull.slang DEFINES CULL_LATE=1)
	# Several cull lists in one dispatch per phase (Engine::IndirectCullBatch).
	swim_add_runtime_shader(IndirectCullBatchReset SOURCE Source/Shaders/Slang/Features/IndirectCullBatch.slang DEFINES CULL_RESET=1)
	swim_add_runtime_shader(IndirectCullBatchEarly SOURCE Source/Shaders/Slang/Features/IndirectCullBatch.slang)
	swim_add_runtime_shader(IndirectCullBatchLate SOURCE Source/Shaders/Slang/Features/IndirectCullBatch.slang DEFINES CULL_LATE=1)
	# Highlight outlines (Engine::Outline).
	swim_add_runtime_shader(OutlineMask SOURCE Source/Shaders/Slang/Features/Outline.slang)
	swim_add_runtime_shader(OutlineComposite SOURCE Source/Shaders/Slang/Features/Outline.slang DEFINES OUTLINE_COMPOSITE=1)
	# A detective's scan of the finished frame (Engine::ScanVision).
	swim_add_runtime_shader(ScanVision SOURCE Source/Shaders/Slang/Features/ScanVision.slang)
	# The opaque scene copied before the transparent pass (RenderGeometryResources::SceneCopy).
	swim_add_runtime_shader(SceneCopy SOURCE Source/Shaders/Slang/Features/SceneCopy.slang)
	# Non-temporal anti-aliasing and sharpening (RenderSettings::AntiAliasing / Sharpening).
	swim_add_runtime_shader(ScreenAaFxaa SOURCE Source/Shaders/Slang/PostProcess/ScreenAntiAliasing.slang DEFINES SCREEN_AA_PASS=0)
	swim_add_runtime_shader(ScreenAaEdges SOURCE Source/Shaders/Slang/PostProcess/ScreenAntiAliasing.slang DEFINES SCREEN_AA_PASS=1)
	swim_add_runtime_shader(ScreenAaWeights SOURCE Source/Shaders/Slang/PostProcess/ScreenAntiAliasing.slang DEFINES SCREEN_AA_PASS=2)
	swim_add_runtime_shader(ScreenAaBlend SOURCE Source/Shaders/Slang/PostProcess/ScreenAntiAliasing.slang DEFINES SCREEN_AA_PASS=3)
	swim_add_runtime_shader(ScreenSharpen SOURCE Source/Shaders/Slang/PostProcess/ScreenAntiAliasing.slang DEFINES SCREEN_AA_PASS=4)
	swim_add_runtime_shader(ScreenBlurDown SOURCE Source/Shaders/Slang/PostProcess/ScreenBlur.slang DEFINES SCREEN_BLUR_PASS=0)
	swim_add_runtime_shader(ScreenBlurUp SOURCE Source/Shaders/Slang/PostProcess/ScreenBlur.slang DEFINES SCREEN_BLUR_PASS=1)
	swim_add_runtime_shader(ScreenBlurComposite SOURCE Source/Shaders/Slang/PostProcess/ScreenBlur.slang DEFINES SCREEN_BLUR_PASS=2)
	# Edit and transition effects on the finished frame (RenderSettings::Effects).
	swim_add_runtime_shader(ScreenEffects SOURCE Source/Shaders/Slang/PostProcess/ScreenEffects.slang)
	# Editing looks on the finished frame (Engine::ScreenLooks, RenderSettings::Looks) and the render mask.
	swim_add_runtime_shader(SceneMaskClear SOURCE Source/Shaders/Slang/Looks/SceneMask.slang DEFINES MASK_PASS=0)
	swim_add_runtime_shader(SceneMaskTable SOURCE Source/Shaders/Slang/Looks/SceneMask.slang DEFINES MASK_PASS=1)
	swim_add_runtime_shader(SceneMask SOURCE Source/Shaders/Slang/Looks/SceneMask.slang DEFINES MASK_PASS=2)
	swim_add_runtime_shader(LookFillMask SOURCE Source/Shaders/Slang/Looks/LookFillMask.slang)
	swim_add_runtime_shader(LookPrefilter SOURCE Source/Shaders/Slang/Looks/LookBlur.slang DEFINES LOOK_BLUR_PASS=0)
	swim_add_runtime_shader(LookDown SOURCE Source/Shaders/Slang/Looks/LookBlur.slang DEFINES LOOK_BLUR_PASS=1)
	swim_add_runtime_shader(LookUp SOURCE Source/Shaders/Slang/Looks/LookBlur.slang DEFINES LOOK_BLUR_PASS=2)
	swim_add_runtime_shader(LookGodRays SOURCE Source/Shaders/Slang/Looks/LookGodRays.slang)
	swim_add_runtime_shader(LookComposite SOURCE Source/Shaders/Slang/Looks/LookComposite.slang)
	swim_add_runtime_shader(LookPixelSort SOURCE Source/Shaders/Slang/Looks/LookPixelSort.slang)
	swim_add_runtime_shader(LookDatamosh SOURCE Source/Shaders/Slang/Looks/LookDatamosh.slang)
	swim_add_runtime_shader(LookFinish SOURCE Source/Shaders/Slang/Looks/LookFinish.slang)
	# Per-pixel motion blur and sub-frame accumulation (RenderSettings::MotionBlur, Subframes).
	swim_add_runtime_shader(MotionBlurPrepare SOURCE Source/Shaders/Slang/PostProcess/MotionBlur.slang DEFINES MOTION_BLUR_PASS=0)
	swim_add_runtime_shader(MotionBlurTileRows SOURCE Source/Shaders/Slang/PostProcess/MotionBlur.slang DEFINES MOTION_BLUR_PASS=1)
	swim_add_runtime_shader(MotionBlurTiles SOURCE Source/Shaders/Slang/PostProcess/MotionBlur.slang DEFINES MOTION_BLUR_PASS=2)
	swim_add_runtime_shader(MotionBlurNeighbors SOURCE Source/Shaders/Slang/PostProcess/MotionBlur.slang DEFINES MOTION_BLUR_PASS=3)
	swim_add_runtime_shader(MotionBlurGather SOURCE Source/Shaders/Slang/PostProcess/MotionBlur.slang DEFINES MOTION_BLUR_PASS=4)
	swim_add_runtime_shader(MotionBlurAccumulate SOURCE Source/Shaders/Slang/PostProcess/MotionBlur.slang DEFINES MOTION_BLUR_ACCUMULATE=1)
	# Screen transitions (Engine::ScreenTransition): every Transitions/<Name>.slang but
	# TransitionCommon is the program Transition<Name> (a new file needs only its registry entry).
	file(GLOB SWIM_TRANSITION_SHADERS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/Source/Shaders/Slang/Transitions/*.slang")
	foreach(transition_source IN LISTS SWIM_TRANSITION_SHADERS)
		get_filename_component(transition_name "${transition_source}" NAME_WE)
		if(NOT transition_name STREQUAL "TransitionCommon")
			swim_add_runtime_shader(Transition${transition_name} SOURCE "${transition_source}")
		endif()
	endforeach()
	swim_add_runtime_shader(TransitionCapture SOURCE Source/Shaders/Slang/Features/TransitionCapture.slang)
	swim_add_runtime_shader(TransitionDepth SOURCE Source/Shaders/Slang/Features/TransitionDepth.slang)
	# Titles over the finished frame (Engine::TitleLayers).
	swim_add_runtime_shader(TitleLayers SOURCE Source/Shaders/Slang/Features/TitleLayers.slang)
	swim_add_runtime_shader(TitleLayersCopy SOURCE Source/Shaders/Slang/Features/TitleLayers.slang DEFINES TITLE_COPY=1)
	swim_add_runtime_shader(TitleLayersAtlas SOURCE Source/Shaders/Slang/Features/TitleLayers.slang DEFINES TITLE_ATLAS=1)
	# Still images over and under the placed scene (Engine::PictureLayers).
	swim_add_runtime_shader(PictureLayers SOURCE Source/Shaders/Slang/Features/PictureLayers.slang)
	swim_add_runtime_shader(PictureLayersCopy SOURCE Source/Shaders/Slang/Features/PictureLayers.slang DEFINES PICTURE_COPY=1)
	swim_add_runtime_shader(PictureLayersClear SOURCE Source/Shaders/Slang/Features/PictureLayers.slang DEFINES PICTURE_CLEAR=1)
	swim_add_runtime_shader(PictureLayersUnder SOURCE Source/Shaders/Slang/Features/PictureLayers.slang DEFINES PICTURE_UNDER=1)
	swim_add_runtime_shader(PictureLayersUpload SOURCE Source/Shaders/Slang/Features/PictureLayers.slang DEFINES PICTURE_UPLOAD=1)
	# Video export: the finished frame as NV12, P010 or RGBA8 for the encoder (Engine::VideoExport).
	swim_add_runtime_shader(ExportConvert SOURCE Source/Shaders/Slang/Features/ExportConvert.slang)
	# Back-face depth (screen-space reflection thickness) from the Forward+ source.
	swim_add_runtime_shader(ForwardBackDepth SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang DEFINES FORWARD_DEPTH_ONLY=1 FORWARD_BACK_DEPTH=1)
	# Multisampled Forward+ (RenderSettings::MsaaSamples): the alpha-to-coverage depth prepass
	# and the resolve to the single-sample targets.
	swim_add_runtime_shader(ForwardDepthCoverage SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang DEFINES FORWARD_DEPTH_ONLY=1 FORWARD_DEPTH_COVERAGE=1)
	swim_add_runtime_shader(ForwardMsaaResolve SOURCE Source/Shaders/Slang/ForwardPlus/ForwardMsaaResolve.slang)
	swim_add_runtime_shader(ForwardMsaaResolveNormal SOURCE Source/Shaders/Slang/ForwardPlus/ForwardMsaaResolve.slang DEFINES MSAA_RESOLVE_TARGETS=4)
	swim_add_runtime_shader(MsaaDepthFarthest SOURCE Source/Shaders/Slang/GpuScene/MsaaDepthFarthest.slang)
	# Path tracing (RenderSettings::Lighting = PathTraced, inline ray queries): mesh import into the
	# ray tracing geometry pool, the path tracer and its temporal accumulation.
	swim_add_runtime_shader(RtMeshImport SOURCE Source/Shaders/Slang/PathTracing/RtMeshImport.slang)
	swim_add_runtime_shader(PathTrace SOURCE Source/Shaders/Slang/PathTracing/PathTrace.slang)
	swim_add_runtime_shader(PathTraceAccumulate SOURCE Source/Shaders/Slang/PathTracing/PathTraceAccumulate.slang)
	swim_add_runtime_shader(PathTraceDetail SOURCE Source/Shaders/Slang/PathTracing/PathTraceDetail.slang)
	swim_add_runtime_shader(PathTraceDetailApply SOURCE Source/Shaders/Slang/PathTracing/PathTraceDetailApply.slang)
	swim_add_runtime_shader(ForwardMsaaResolveColor SOURCE Source/Shaders/Slang/ForwardPlus/ForwardMsaaResolve.slang DEFINES MSAA_RESOLVE_TARGETS=1)
	# Upscaling (RenderSettings::Upscaling): the render-size guides at the frame's size, and the
	# frame generator's UI layer.
	swim_add_runtime_shader(UpscaleGuides SOURCE Source/Shaders/Slang/Temporal/UpscaleGuides.slang)
	swim_add_runtime_shader(UpscaleUi SOURCE Source/Shaders/Slang/Temporal/UpscaleGuides.slang DEFINES UPSCALE_UI=1)
	swim_add_runtime_shader(SkyCubemap SOURCE Source/Shaders/Slang/Runtime/SkyBackground.slang DEFINES SKY_CUBEMAP=1)
	swim_add_runtime_shader(VolumetricCloudsEnvironment SOURCE Source/Shaders/Slang/Features/VolumetricClouds.slang DEFINES CLOUDS_ENVIRONMENT=1)
	# Reflection probes (Engine/Systems/Renderer/Reflections): capture resolve and a
	# prefilter that keeps the captured distance in alpha.
	swim_add_runtime_shader(ReflectionProbeResolve SOURCE Source/Shaders/Slang/Reflections/ReflectionProbeResolve.slang)
	swim_add_runtime_shader(ReflectionProbePrefilter SOURCE Source/Shaders/Slang/Environment/EnvironmentPrefilter.slang DEFINES PREFILTER_KEEP_ALPHA=1)
	# Planar reflections (Engine/Systems/Renderer/Reflections/PlanarReflectionRenderer): resolves a
	# capture into its atlas layer with the distances the composite's lookup marches with.
	swim_add_runtime_shader(PlanarReflectionResolve SOURCE Source/Shaders/Slang/Reflections/PlanarReflectionResolve.slang)
	# Folds feature contributions (the clouds above) into the environment cube.
	swim_add_runtime_shader(EnvironmentOverlay SOURCE Source/Shaders/Slang/Environment/EnvironmentOverlay.slang)
	swim_add_slang_program(SwimForwardDepth
		RUNTIME_NAME ForwardDepth
		REQUIRED
		SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES FORWARD_DEPTH_ONLY=1
	)
	swim_add_slang_program(SwimForwardOpaquePrepassed
		RUNTIME_NAME ForwardOpaquePrepassed
		REQUIRED
		SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES FORWARD_PREPASSED=1
	)
	swim_add_slang_program(SwimForwardOpaqueDeferred
		RUNTIME_NAME ForwardOpaqueDeferred
		SOURCE Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES FORWARD_PREPASSED=1 FORWARD_DEFERRED_LOCAL=1
	)
	swim_add_slang_program(SwimScreenSpaceReflectionTemporal
		RUNTIME_NAME ScreenSpaceReflectionTemporal
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceReflectionTemporal.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimForwardLocalLights
		RUNTIME_NAME ForwardLocalLights
		SOURCE Source/Shaders/Slang/ForwardPlus/ForwardLocalLights.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Shadow maps (Phase 16, items 70-72): depth-only and alpha-tested casters.
	swim_add_slang_program(SwimShadowDepth
		RUNTIME_NAME ShadowDepth
		REQUIRED
		SOURCE Source/Shaders/Slang/Shadows/ShadowDepth.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimShadowMasked
		RUNTIME_NAME ShadowMasked
		REQUIRED
		SOURCE Source/Shaders/Slang/Shadows/ShadowDepth.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES SHADOW_ALPHA_TEST=1
	)
	swim_add_slang_program(SwimShadowClear
		RUNTIME_NAME ShadowClear
		SOURCE Source/Shaders/Slang/Shadows/ShadowClear.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimShadowRestore
		RUNTIME_NAME ShadowRestore
		SOURCE Source/Shaders/Slang/Shadows/ShadowClear.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES SHADOW_RESTORE=1
	)
	# Post-processing (items 73-74): histogram, exposure, bloom and the composite.
	swim_add_slang_program(SwimPostHistogram
		RUNTIME_NAME PostHistogram
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostHistogram.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimPostExposure
		RUNTIME_NAME PostExposure
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostExposure.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimPostBloomDownsample
		RUNTIME_NAME PostBloomDownsample
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostBloomDownsample.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimPostBloomUpsample
		RUNTIME_NAME PostBloomUpsample
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostBloomUpsample.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimPostComposite
		RUNTIME_NAME PostComposite
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostComposite.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimPostCompositeHdr
		RUNTIME_NAME PostCompositeHdr
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostComposite.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES POST_OUTPUT_HDR=1
	)
	swim_add_slang_program(SwimPostCompositeRaster
		RUNTIME_NAME PostCompositeRaster
		REQUIRED
		SOURCE Source/Shaders/Slang/PostProcess/PostComposite.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES POST_COMPOSITE_RASTER=1
	)
	# Temporal anti-aliasing (item 75).
	swim_add_slang_program(SwimTemporalResolve
		RUNTIME_NAME TemporalResolve
		REQUIRED
		SOURCE Source/Shaders/Slang/Temporal/TemporalResolve.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Screen-space ambient occlusion, reflections and fog (item 76).
	swim_add_slang_program(SwimScreenSpaceAo
		RUNTIME_NAME ScreenSpaceAo
		REQUIRED
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceAo.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimScreenSpaceBlur
		RUNTIME_NAME ScreenSpaceBlur
		REQUIRED
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceBlur.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimScreenSpaceCompositeHalf
		RUNTIME_NAME ScreenSpaceCompositeHalf
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceComposite.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
		DEFINES SCREEN_SPACE_HALF_CACHE=1
	)
	swim_add_slang_program(SwimScreenSpaceLinearDepth
		RUNTIME_NAME ScreenSpaceLinearDepth
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceLinearDepth.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimScreenSpaceComposite
		RUNTIME_NAME ScreenSpaceComposite
		REQUIRED
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceComposite.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimScreenSpaceReflection
		RUNTIME_NAME ScreenSpaceReflection
		REQUIRED
		SOURCE Source/Shaders/Slang/ScreenSpace/ScreenSpaceReflection.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# GPU particles (item 77).
	swim_add_slang_program(SwimParticleSimulate
		RUNTIME_NAME ParticleSimulate
		REQUIRED
		SOURCE Source/Shaders/Slang/Particles/ParticleSimulate.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimParticleEmit
		RUNTIME_NAME ParticleEmit
		REQUIRED
		SOURCE Source/Shaders/Slang/Particles/ParticleEmit.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimParticleCompact
		RUNTIME_NAME ParticleCompact
		REQUIRED
		SOURCE Source/Shaders/Slang/Particles/ParticleCompact.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimParticleFinalize
		RUNTIME_NAME ParticleFinalize
		REQUIRED
		SOURCE Source/Shaders/Slang/Particles/ParticleFinalize.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimParticleRender
		RUNTIME_NAME ParticleRender
		REQUIRED
		SOURCE Source/Shaders/Slang/Particles/ParticleRender.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Retained UI and text quads (item 79).
	swim_add_slang_program(SwimUiQuad
		RUNTIME_NAME UiQuad
		REQUIRED
		SOURCE Source/Shaders/Slang/Ui/UiQuad.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimSceneViewport
		RUNTIME_NAME SceneViewport
		REQUIRED
		SOURCE Source/Shaders/Slang/Ui/SceneViewport.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# GPU skinning and morph targets (item 78).
	swim_add_slang_program(SwimSkinning
		RUNTIME_NAME Skinning
		REQUIRED
		SOURCE Source/Shaders/Slang/Skinning/Skinning.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimForwardTransparentSort
		RUNTIME_NAME ForwardTransparentSort
		REQUIRED
		SOURCE Source/Shaders/Slang/ForwardPlus/ForwardTransparentSort.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimRhiGpuDrivenDraw
		SOURCE Source/Shaders/Slang/RhiSmoke/GpuDrivenDraw.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	# Runtime-only programs (Phase 23): presentation onto the swapchain and the sky
	# background drawn before Clustered Forward+.
	swim_add_slang_program(SwimRuntimePresent
		RUNTIME_NAME Present
		REQUIRED
		SOURCE Source/Shaders/Slang/Runtime/Present.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	swim_add_slang_program(SwimRuntimeSkyBackground
		RUNTIME_NAME SkyBackground
		REQUIRED
		SOURCE Source/Shaders/Slang/Runtime/SkyBackground.slang
		PROFILE spirv_1_5
		INCLUDE_DIRECTORIES Source/Shaders/Slang
	)
	add_custom_target(SwimRhiSmokeShaders
		DEPENDS "${SwimRhiTriangle_SPIRV}" "${SwimRhiTriangle_REFLECTION}"
			"${SwimRhiTexture_SPIRV}" "${SwimRhiTexture_REFLECTION}"
			"${SwimRhiVertexInput_SPIRV}" "${SwimRhiVertexInput_REFLECTION}"
			"${SwimRhiPushConstants_SPIRV}" "${SwimRhiPushConstants_REFLECTION}"
			"${SwimRhiCompute_SPIRV}" "${SwimRhiCompute_REFLECTION}"
			"${SwimRhiStorageTexture_SPIRV}" "${SwimRhiStorageTexture_REFLECTION}"
			"${SwimRhiScopedCompute_SPIRV}" "${SwimRhiScopedCompute_REFLECTION}"
			"${SwimRhiScopedGraphics_SPIRV}" "${SwimRhiScopedGraphics_REFLECTION}"
			"${SwimRhiDescriptorArrays_SPIRV}" "${SwimRhiDescriptorArrays_REFLECTION}"
			"${SwimRhiSampledInteger_SPIRV}" "${SwimRhiSampledInteger_REFLECTION}"
			"${SwimRhiSampledDimensions_SPIRV}" "${SwimRhiSampledDimensions_REFLECTION}"
			"${SwimRhiSampledCubeArray_SPIRV}" "${SwimRhiSampledCubeArray_REFLECTION}"
			"${SwimRhiDepthSampling_SPIRV}" "${SwimRhiDepthSampling_REFLECTION}"
			"${SwimRhiNestedParameters_SPIRV}" "${SwimRhiNestedParameters_REFLECTION}"
			"${SwimRhiNestedGraphics_SPIRV}" "${SwimRhiNestedGraphics_REFLECTION}"
			"${SwimRhiBindless_SPIRV}" "${SwimRhiBindless_REFLECTION}"
			"${SwimRhiGpuSceneProbe_SPIRV}" "${SwimRhiGpuSceneProbe_REFLECTION}"
			"${SwimGpuVisibility_SPIRV}" "${SwimGpuVisibility_REFLECTION}"
			"${SwimHzbReduce_SPIRV}" "${SwimHzbReduce_REFLECTION}"
			"${SwimStandardMaterialProbe_SPIRV}" "${SwimStandardMaterialProbe_REFLECTION}"
			"${SwimRhiStandardPbrProbe_SPIRV}" "${SwimRhiStandardPbrProbe_REFLECTION}"
			"${SwimRhiStandardMaterialDraw_SPIRV}" "${SwimRhiStandardMaterialDraw_REFLECTION}"
			"${SwimRhiGpuDrivenDraw_SPIRV}" "${SwimRhiGpuDrivenDraw_REFLECTION}"
			"${SwimRhiGpuLightProbe_SPIRV}" "${SwimRhiGpuLightProbe_REFLECTION}"
			"${SwimClusterLightCull_SPIRV}" "${SwimClusterLightCull_REFLECTION}"
			"${SwimClusterBounds_SPIRV}" "${SwimClusterBounds_REFLECTION}"
			"${SwimClusterAssign_SPIRV}" "${SwimClusterAssign_REFLECTION}"
			"${SwimClusterScan_SPIRV}" "${SwimClusterScan_REFLECTION}"
			"${SwimClusterHeatmap_SPIRV}" "${SwimClusterHeatmap_REFLECTION}"
			"${SwimRhiClusteredLightProbe_SPIRV}" "${SwimRhiClusteredLightProbe_REFLECTION}"
			"${SwimForwardOpaque_SPIRV}" "${SwimForwardOpaque_REFLECTION}"
			"${SwimForwardTransparent_SPIRV}" "${SwimForwardTransparent_REFLECTION}"
			"${SwimForwardDepth_SPIRV}" "${SwimForwardDepth_REFLECTION}"
			"${SwimForwardOpaquePrepassed_SPIRV}" "${SwimForwardOpaquePrepassed_REFLECTION}"
			"${SwimForwardOpaqueDeferred_SPIRV}" "${SwimForwardOpaqueDeferred_REFLECTION}"
			"${SwimForwardLocalLights_SPIRV}" "${SwimForwardLocalLights_REFLECTION}"
			"${SwimScreenSpaceReflectionTemporal_SPIRV}" "${SwimScreenSpaceReflectionTemporal_REFLECTION}"
			"${SwimScreenSpaceLinearDepth_SPIRV}" "${SwimScreenSpaceLinearDepth_REFLECTION}"
			"${SwimScreenSpaceCompositeHalf_SPIRV}" "${SwimScreenSpaceCompositeHalf_REFLECTION}"
			"${SwimForwardTransparentSort_SPIRV}" "${SwimForwardTransparentSort_REFLECTION}"
			"${SwimShadowDepth_SPIRV}" "${SwimShadowDepth_REFLECTION}"
			"${SwimShadowMasked_SPIRV}" "${SwimShadowMasked_REFLECTION}"
			"${SwimShadowClear_SPIRV}" "${SwimShadowClear_REFLECTION}"
			"${SwimShadowRestore_SPIRV}" "${SwimShadowRestore_REFLECTION}"
			"${SwimPostHistogram_SPIRV}" "${SwimPostHistogram_REFLECTION}"
			"${SwimPostExposure_SPIRV}" "${SwimPostExposure_REFLECTION}"
			"${SwimPostBloomDownsample_SPIRV}" "${SwimPostBloomDownsample_REFLECTION}"
			"${SwimPostBloomUpsample_SPIRV}" "${SwimPostBloomUpsample_REFLECTION}"
			"${SwimPostComposite_SPIRV}" "${SwimPostComposite_REFLECTION}"
			"${SwimPostCompositeHdr_SPIRV}" "${SwimPostCompositeHdr_REFLECTION}"
			"${SwimTemporalResolve_SPIRV}" "${SwimTemporalResolve_REFLECTION}"
			"${SwimScreenSpaceAo_SPIRV}" "${SwimScreenSpaceAo_REFLECTION}"
			"${SwimScreenSpaceBlur_SPIRV}" "${SwimScreenSpaceBlur_REFLECTION}"
			"${SwimScreenSpaceComposite_SPIRV}" "${SwimScreenSpaceComposite_REFLECTION}"
			"${SwimScreenSpaceReflection_SPIRV}" "${SwimScreenSpaceReflection_REFLECTION}"
			"${SwimSkinning_SPIRV}" "${SwimSkinning_REFLECTION}"
			"${SwimUiQuad_SPIRV}" "${SwimUiQuad_REFLECTION}"
			"${SwimParticleSimulate_SPIRV}" "${SwimParticleSimulate_REFLECTION}"
			"${SwimParticleEmit_SPIRV}" "${SwimParticleEmit_REFLECTION}"
			"${SwimParticleCompact_SPIRV}" "${SwimParticleCompact_REFLECTION}"
			"${SwimParticleFinalize_SPIRV}" "${SwimParticleFinalize_REFLECTION}"
			"${SwimParticleRender_SPIRV}" "${SwimParticleRender_REFLECTION}"
			"${SwimEnvironmentSky_SPIRV}" "${SwimEnvironmentSky_REFLECTION}"
			"${SwimEnvironmentDownsample_SPIRV}" "${SwimEnvironmentDownsample_REFLECTION}"
			"${SwimEnvironmentPrefilter_SPIRV}" "${SwimEnvironmentPrefilter_REFLECTION}"
			"${SwimEnvironmentIrradiance_SPIRV}" "${SwimEnvironmentIrradiance_REFLECTION}"
			"${SwimEnvironmentBrdfLut_SPIRV}" "${SwimEnvironmentBrdfLut_REFLECTION}"
			"${SwimRhiPbrGallery_SPIRV}" "${SwimRhiPbrGallery_REFLECTION}"
		SOURCES Source/Shaders/Slang/RhiSmoke/NestedParameters.slang
			Source/Shaders/Slang/RhiSmoke/NestedGraphics.slang
			Source/Shaders/Slang/RhiSmoke/DepthSampling.slang
			Source/Shaders/Slang/RhiSmoke/Triangle.slang Source/Shaders/Slang/RhiSmoke/Texture.slang
			Source/Shaders/Slang/RhiSmoke/VertexInput.slang Source/Shaders/Slang/RhiSmoke/PushConstants.slang
			Source/Shaders/Slang/RhiSmoke/Compute.slang Source/Shaders/Slang/RhiSmoke/StorageTexture.slang
			Source/Shaders/Slang/RhiSmoke/ScopedCompute.slang Source/Shaders/Slang/RhiSmoke/ScopedGraphics.slang
			Source/Shaders/Slang/RhiSmoke/DescriptorArrays.slang
			Source/Shaders/Slang/RhiSmoke/SampledInteger.slang
			Source/Shaders/Slang/RhiSmoke/SampledDimensions.slang
			Source/Shaders/Slang/RhiSmoke/Bindless.slang
			Source/Shaders/Slang/RhiSmoke/GpuSceneProbe.slang
			Source/Shaders/Slang/GpuScene/GpuSceneRecords.slang
			Source/Shaders/Slang/GpuScene/GeometryRecords.slang
			Source/Shaders/Slang/GpuScene/VisibilityRecords.slang
			Source/Shaders/Slang/GpuScene/GpuVisibility.slang
			Source/Shaders/Slang/GpuScene/HzbReduce.slang
			Source/Shaders/Slang/Materials/StandardMaterialParameters.slang
			Source/Shaders/Slang/Materials/StandardMaterialProbe.slang
			Source/Shaders/Slang/Materials/StandardPbr.slang
			Source/Shaders/Slang/RhiSmoke/StandardPbrProbe.slang
			Source/Shaders/Slang/RhiSmoke/StandardMaterialDraw.slang
			Source/Shaders/Slang/RhiSmoke/GpuDrivenDraw.slang
			Source/Shaders/Slang/Environment/EnvironmentCommon.slang
			Source/Shaders/Slang/Environment/EnvironmentLighting.slang
			Source/Shaders/Slang/Environment/EnvironmentSky.slang
			Source/Shaders/Slang/Environment/EnvironmentDownsample.slang
			Source/Shaders/Slang/Environment/EnvironmentPrefilter.slang
			Source/Shaders/Slang/Environment/EnvironmentIrradiance.slang
			Source/Shaders/Slang/Environment/EnvironmentBrdfLut.slang
			Source/Shaders/Slang/Environment/EnvironmentOverlay.slang
			Source/Shaders/Slang/RhiSmoke/PbrGallery.slang
			Source/Shaders/Slang/Lights/GpuLightRecords.slang
			Source/Shaders/Slang/RhiSmoke/GpuLightProbe.slang
			Source/Shaders/Slang/ClusteredLighting/ClusterGrid.slang
			Source/Shaders/Slang/ClusteredLighting/ClusteredLighting.slang
			Source/Shaders/Slang/ClusteredLighting/ClusterLightCull.slang
			Source/Shaders/Slang/ClusteredLighting/ClusterBounds.slang
			Source/Shaders/Slang/ClusteredLighting/ClusterAssign.slang
			Source/Shaders/Slang/ClusteredLighting/ClusterScan.slang
			Source/Shaders/Slang/ClusteredLighting/ClusterHeatmap.slang
			Source/Shaders/Slang/RhiSmoke/ClusteredLightProbe.slang
			Source/Shaders/Slang/ForwardPlus/ForwardPlusRecords.slang
			Source/Shaders/Slang/ForwardPlus/ClusteredForward.slang
			Source/Shaders/Slang/ForwardPlus/ForwardTransparentSort.slang
			Source/Shaders/Slang/ForwardPlus/ForwardLocalLights.slang
			Source/Shaders/Slang/ScreenSpace/ScreenSpaceReflectionTemporal.slang
			Source/Shaders/Slang/Shadows/ShadowRecords.slang
			Source/Shaders/Slang/Shadows/ShadowDepth.slang
			Source/Shaders/Slang/Shadows/ShadowClear.slang
			Source/Shaders/Slang/PostProcess/PostProcessRecords.slang
			Source/Shaders/Slang/PostProcess/PostHistogram.slang
			Source/Shaders/Slang/PostProcess/PostExposure.slang
			Source/Shaders/Slang/PostProcess/PostBloomDownsample.slang
			Source/Shaders/Slang/PostProcess/PostBloomUpsample.slang
			Source/Shaders/Slang/PostProcess/PostComposite.slang
			Source/Shaders/Slang/Temporal/TemporalRecords.slang
			Source/Shaders/Slang/Temporal/TemporalResolve.slang
			Source/Shaders/Slang/ScreenSpace/ScreenSpaceRecords.slang
			Source/Shaders/Slang/ScreenSpace/ScreenSpaceAo.slang
			Source/Shaders/Slang/ScreenSpace/ScreenSpaceBlur.slang
			Source/Shaders/Slang/ScreenSpace/ScreenSpaceComposite.slang
			Source/Shaders/Slang/ScreenSpace/ScreenSpaceReflection.slang
			Source/Shaders/Slang/Particles/ParticleRecords.slang
			Source/Shaders/Slang/Particles/ParticleSimulate.slang
			Source/Shaders/Slang/Particles/ParticleEmit.slang
			Source/Shaders/Slang/Particles/ParticleCompact.slang
			Source/Shaders/Slang/Particles/ParticleFinalize.slang
			Source/Shaders/Slang/Particles/ParticleRender.slang
			Source/Shaders/Slang/Skinning/SkinningRecords.slang
			Source/Shaders/Slang/Skinning/Skinning.slang
			Source/Shaders/Slang/Ui/UiRecords.slang
			Source/Shaders/Slang/Ui/UiQuad.slang
	)
	swim_set_solution_folder(SwimRhiSmokeShaders "${SWIM_SOLUTION_FOLDER_TESTS}")
endif()

# The backend-neutral modern renderer foundation: RenderGraph plus the GPU
# resource registries (Resources/), paged GeometryHeap (Geometry/), the
# persistent GPU Scene (GpuScene/), GPU-driven visibility (Visibility/), materials,
# image-based lighting (Environment/), the GPU light buffer (Lights/),
# clustered light assignment (ClusteredLighting/), shadow maps (Shadows/),
# Clustered Forward+ (ForwardPlus/), post-processing (PostProcess/), temporal
# anti-aliasing (Temporal/), screen-space AO, reflections and fog (ScreenSpace/),
# GPU particles (Particles/), GPU skinning (Skinning/) and the asset
# residency layer (Residency/, listed separately below) built on them. None of it
# includes a native backend or scene/ECS header; only Residency/ reaches Assets,
# IO and Jobs.
file(GLOB_RECURSE SWIM_RENDER_GRAPH_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RenderGraph/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RenderGraph/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Resources/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Resources/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Geometry/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Geometry/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/GpuScene/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/GpuScene/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Visibility/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Visibility/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Materials/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Materials/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/GpuMaterials/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/GpuMaterials/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Environment/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Environment/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Lights/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Lights/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/ClusteredLighting/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/ClusteredLighting/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Shadows/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Shadows/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/ForwardPlus/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/ForwardPlus/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/PostProcess/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/PostProcess/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Temporal/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Temporal/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/ScreenSpace/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/ScreenSpace/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Particles/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Particles/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Skinning/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Skinning/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Reflections/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Reflections/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/PathTracing/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/PathTracing/*.h
)

# EnTT -> GPU Scene extraction (Scene/RenderExtraction, excluding its Runtime/
# adapters, which need the full Transform/Scene runtime). SwimEngine compiles it
# through its own glob; SwimTests adds it wherever EnTT is available.
file(GLOB SWIM_SCENE_RENDER_EXTRACTION_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Scene/RenderExtraction/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Scene/RenderExtraction/*.h
)

# CPU animation runtime (Systems/Animation): skeletons, clip sampling, pose
# blending, layered state machines, root motion, sockets and skinning palettes.
# It reaches only Assets' plain asset structs and Jobs; nothing renderer- or
# scene-specific. SwimEngine compiles it through its own Source/Engine glob.
file(GLOB_RECURSE SWIM_ANIMATION_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Animation/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Animation/*.h
)

# Scene recording/playback and the MCP-style tool server (Systems/Replay,
# Systems/Tooling): standard library plus the animation math. Their Runtime/
# folders (entity scene adapters, socket transports) compile only into SwimEngine.
file(GLOB_RECURSE SWIM_REPLAY_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Replay/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Replay/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Tooling/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Tooling/*.h
)
list(FILTER SWIM_REPLAY_SOURCES EXCLUDE REGEX "/Runtime/")
# Replay types stay in the core (scene components carry replay annotations).
if(NOT SWIM_WITH_REPLAY_EDITOR)
	list(FILTER SWIM_REPLAY_SOURCES INCLUDE REGEX "/Systems/(Replay/ReplayTypes|Tooling/)")
endif()

# Item 79 text/UI runtime. Third-party headers stay in Text implementation
# files; public contracts, UI layout and paint records use Swim types only.
# The UI renderer (Renderer/UiRendering: graph pass, atlas residency, CPU
# reference) consumes the UI paint output and glyph atlas pages, so it compiles
# wherever the text/UI module does. Systems/UiInput adapts the Input snapshot.
# Renderer/TextFeatures holds render features that draw text (titles); they
# need the Text module too.
set(SWIM_TEXT_UI_SOURCES "")
set(SWIM_RENDER_UI_SOURCES "")
set(SWIM_UI_INPUT_SOURCES "")
if(SWIM_TEXT_DEPENDENCIES_AVAILABLE)
	file(GLOB_RECURSE SWIM_TEXT_UI_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Text/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Text/*.h
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/UI/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/UI/*.h
	)
	file(GLOB_RECURSE SWIM_RENDER_UI_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/UiRendering/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/UiRendering/*.h
	)
	file(GLOB_RECURSE SWIM_UI_INPUT_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/UiInput/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/UiInput/*.h
	)
endif()

# Residency/ connects Assets + async IO + Jobs to the GPU residency layers, so it
# is compiled only where those foundation sources are (never with offline stubs).
file(GLOB_RECURSE SWIM_RENDER_RESIDENCY_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Residency/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/Residency/*.h
)

file(GLOB_RECURSE SWIM_JOB_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/Jobs/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/Jobs/*.h
)

file(GLOB_RECURSE SWIM_IO_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/IO/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/IO/*.h
)

set(SWIM_CORE_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/EngineConfig.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/EngineConfig.h
	${PROJECT_SOURCE_DIR}/Source/Engine/EngineState.h
)

# Swim::Rhi used to be a header-only INTERFACE target that existed only to
# carry these three files' include path -- ${PROJECT_SOURCE_DIR}/Source, which
# every consumer below already sets directly. It is not re-declared: the RHI
# contract headers are picked up automatically wherever Source/Engine/... is
# globbed (SwimEngine's own source list, for example), same as any other
# engine header.

# Upscaling, frame generation and latency reduction for both backends (optional,
# cmake/StreamlineDependencies.cmake).
include(cmake/StreamlineDependencies.cmake)

# The modern Vulkan backend is a cross-platform foundation target, independent
# from the still-Windows-only legacy renderer. Its third-party bootstrap stack
# stays private so Vulkan implementation types cannot leak through Swim::Rhi.
if(SWIM_ENABLE_VULKAN_RHI AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
	set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/Vulkan RHI")
	include(cmake/VulkanRhiDependencies.cmake)
	set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
	unset(SWIM_SAVED_CMAKE_FOLDER)

	file(GLOB_RECURSE SWIM_VULKAN_RHI_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RHI/Backends/Vulkan/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RHI/Backends/Vulkan/*.h
	)
	set(SWIM_VULKAN_RHI_AVAILABLE TRUE)

	# Whichever target compiles ${SWIM_VULKAN_RHI_SOURCES} needs these PRIVATE
	# third-party bootstrap dependencies and definitions -- previously private
	# to the now-retired SwimRhiVulkan target, now applied at each consumer.
	set(SWIM_VULKAN_RHI_PRIVATE_LIBS
		volk::volk vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator
	)
	set(SWIM_VULKAN_RHI_PRIVATE_DEFINITIONS
		VMA_STATIC_VULKAN_FUNCTIONS=0
		VMA_DYNAMIC_VULKAN_FUNCTIONS=1
		VMA_VULKAN_VERSION=1003000
		$<$<CONFIG:Debug>:SWIM_VULKAN_VALIDATION=1>
	)
endif()

# The Direct3D 12 backend beside Vulkan (Windows): RenderDevice selects it with --rhi=d3d12
# and falls back to Vulkan. Only the Windows SDK's own libraries.
if(WIN32 AND SWIM_ENABLE_D3D12_RHI AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	file(GLOB_RECURSE SWIM_D3D12_RHI_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RHI/Backends/D3D12/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RHI/Backends/D3D12/*.h
	)
	set(SWIM_D3D12_RHI_AVAILABLE TRUE)
	set(SWIM_D3D12_RHI_PRIVATE_LIBS d3d12 dxgi dxguid)
	set(SWIM_D3D12_RHI_PRIVATE_DEFINITIONS SWIM_RHI_D3D12=1)
endif()

# Generic physics is part of the cross-platform foundation. Keep the concrete
# PhysX implementation behind the legacy/runtime gate, but compile this API and
# its shared backend contract on Linux too so portable C++ errors are caught
# before an expensive Windows dependency build.
# Under offline dependency stubs there is no real physics implementation to
# compile (build-layout verification only); SWIM_PHYSICS_SOURCES stays empty
# and consumers still get glm::glm's include path wherever they need physics
# headers, matching the old SwimPhysics INTERFACE stub's only real content.
set(SWIM_PHYSICS_SOURCES "")
if(NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	file(GLOB_RECURSE SWIM_PHYSICS_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Physics/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Physics/*.h
	)
	list(FILTER SWIM_PHYSICS_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/Physics/Backends/")
endif()
# Every consumer that compiles SWIM_PHYSICS_SOURCES (or just needs the
# generic physics headers) links glm::glm PRIVATE -- this was SwimPhysics's
# only real dependency (PUBLIC glm::glm, no PhysX/Jolt/EnTT/Scene coupling).

# Jolt is the first concrete cross-platform physics backend. Keep its dependency
# and implementation before the legacy-runtime return so Linux compiles and runs
# the same backend contract used on Windows.
if(SWIM_ENABLE_JOLT_BACKEND AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
	set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}/Jolt")
	include(cmake/JoltDependencies.cmake)
	set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
	unset(SWIM_SAVED_CMAKE_FOLDER)

	file(GLOB_RECURSE SWIM_JOLT_BACKEND_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Physics/Backends/Jolt/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Physics/Backends/Jolt/*.h
	)
	set(SWIM_JOLT_BACKEND_AVAILABLE TRUE)
	# Whichever target compiles ${SWIM_JOLT_BACKEND_SOURCES} links Swim::Jolt
	# PRIVATE and also needs SWIM_PHYSICS_SOURCES compiled in somewhere in the
	# same binary -- previously PUBLIC Swim::Physics on the retired
	# SwimPhysicsJolt target.
endif()

# Examples are deliberately small consumers proving modules are usable
# outside SwimEngine. They now compile the module sources they need directly
# (see "Engine module source discovery" above) instead of linking a module
# library -- each is its own final binary, so there is no duplicate-symbol
# risk in doing so.
if(SWIM_BUILD_PLATFORM_EXAMPLE)
	add_executable(SwimHelloWindow EXCLUDE_FROM_ALL Source/Examples/HelloWindow.cpp ${SWIM_PLATFORM_SOURCES})
	target_link_libraries(SwimHelloWindow PRIVATE ${SWIM_SDL3_TARGET})
	target_include_directories(SwimHelloWindow PRIVATE ${PROJECT_SOURCE_DIR}/Source)
	target_compile_definitions(SwimHelloWindow PRIVATE
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
	)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES Source/Examples/HelloWindow.cpp ${SWIM_PLATFORM_SOURCES})
	swim_set_solution_folder(SwimHelloWindow "${SWIM_SOLUTION_FOLDER_EXAMPLES}")

	add_executable(SwimHeadlessPlatform EXCLUDE_FROM_ALL Source/Examples/HeadlessPlatform.cpp ${SWIM_PLATFORM_SOURCES})
	target_link_libraries(SwimHeadlessPlatform PRIVATE ${SWIM_SDL3_TARGET})
	target_include_directories(SwimHeadlessPlatform PRIVATE ${PROJECT_SOURCE_DIR}/Source)
	target_compile_definitions(SwimHeadlessPlatform PRIVATE
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
	)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES Source/Examples/HeadlessPlatform.cpp ${SWIM_PLATFORM_SOURCES})
	swim_set_solution_folder(SwimHeadlessPlatform "${SWIM_SOLUTION_FOLDER_EXAMPLES}")
endif()

# The sampling CPU profiler of scripts/profiling (no administrator rights needed; see
# docs/Profiling.md). Built on request: cmake --build <dir> --target SwimStackSampler.
if(WIN32)
	add_executable(SwimStackSampler EXCLUDE_FROM_ALL Source/Tools/StackSampler/StackSamplerMain.cpp)
	target_link_libraries(SwimStackSampler PRIVATE dbghelp winmm)
	target_compile_features(SwimStackSampler PRIVATE cxx_std_20)
	if(MSVC)
		target_compile_options(SwimStackSampler PRIVATE /utf-8 /W3 /permissive-)
	endif()
	swim_set_solution_folder(SwimStackSampler "${SWIM_SOLUTION_FOLDER_TOOLS}")
endif()

if(SWIM_BUILD_FOUNDATION_TESTS)
	add_executable(SwimHeadlessCoreAssets EXCLUDE_FROM_ALL
		Source/Examples/HeadlessCoreAssets.cpp
		${SWIM_CORE_SOURCES}
		${SWIM_MEMORY_SOURCES}
		${SWIM_JOB_SOURCES}
		${SWIM_ASSET_SOURCES}
	)
	target_link_libraries(SwimHeadlessCoreAssets PRIVATE Swim::Mimalloc Swim::EnkiTS)
	target_include_directories(SwimHeadlessCoreAssets PRIVATE ${PROJECT_SOURCE_DIR}/Source)
	target_compile_definitions(SwimHeadlessCoreAssets PRIVATE
		SWIM_MEMORY_USE_MIMALLOC=$<BOOL:${SWIM_MEMORY_USE_MIMALLOC}>
		SWIM_JOBS_USE_ENKITS=$<BOOL:${SWIM_JOBS_USE_ENKITS}>
	)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES
		Source/Examples/HeadlessCoreAssets.cpp
		${SWIM_CORE_SOURCES}
		${SWIM_MEMORY_SOURCES}
		${SWIM_JOB_SOURCES}
		${SWIM_ASSET_SOURCES}
	)
	swim_set_solution_folder(SwimHeadlessCoreAssets "${SWIM_SOLUTION_FOLDER_EXAMPLES}")
endif()

if(NOT SWIM_BUILD_ENGINE)
	# Foundation-only configure: define the test program now, with whatever
	# module targets this configuration actually has.
	if(SWIM_BUILD_FOUNDATION_TESTS)
		swim_configure_tests()
	endif()
	return()
endif()

if(NOT SWIM_VULKAN_RHI_AVAILABLE AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	message(FATAL_ERROR
		"The SwimEngine runtime renders through the modern Vulkan RHI. Enable SWIM_ENABLE_VULKAN_RHI "
		"(or configure with -DSWIM_BUILD_ENGINE=OFF for a foundation-only build)."
	)
endif()

# Runtime third-party dependencies (EnTT, spdlog). The legacy OpenGL loader (glad),
# nlohmann/json, stb, zstd and the Basis transcoder left with the legacy renderer
# (Phase 22); their old rules live in Deprecated/cmake/LegacyDependencies.cmake.txt.
set(SWIM_SAVED_CMAKE_FOLDER "${CMAKE_FOLDER}")
set(CMAKE_FOLDER "${SWIM_SOLUTION_FOLDER_THIRD_PARTY}")
include(cmake/Dependencies.cmake)
set(CMAKE_FOLDER "${SWIM_SAVED_CMAKE_FOLDER}")
unset(SWIM_SAVED_CMAKE_FOLDER)

if(SWIM_ENABLE_PHYSX_BACKEND)
	file(GLOB_RECURSE SWIM_PHYSX_BACKEND_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Physics/Backends/PhysX/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Physics/Backends/PhysX/*.h
	)
	set(SWIM_PHYSX_BACKEND_AVAILABLE TRUE)
	# Whichever target compiles ${SWIM_PHYSX_BACKEND_SOURCES} links Swim::PhysX
	# PRIVATE, needs SWIM_PHYSICS_SOURCES compiled in somewhere in the same
	# binary (previously PUBLIC Swim::Physics on the retired
	# SwimPhysicsPhysX target), and -- if SwimPhysXBuild exists -- must
	# add_dependencies() on it so the external PhysX SDK build runs first.
endif()

if(SWIM_OFFLINE_DEPENDENCY_STUBS)
	add_library(SwimVulkan INTERFACE)
	add_library(Vulkan::Vulkan ALIAS SwimVulkan)
endif()

# Platform, Input, Commands, Memory, Jobs, IO, and Core (EngineConfig/
# EngineState) all used to be excluded here because they were compiled once
# by their own module target and linked in. They are no longer separate
# targets, so nothing excludes them any more: this recursive glob just picks
# them up along with the rest of Source/Engine directly. Their former
# module-private link libraries (SDL3, mimalloc, enkiTS, ...) and compile
# definitions are applied directly to SwimEngine below instead of coming
# from a module's own target_link_libraries()/target_compile_definitions().
#
# Systems/Physics/ and Systems/Renderer/RHI/Backends/ stay excluded: those
# subtrees are feature-gated (physics backend choice, SWIM_ENABLE_VULKAN_RHI)
# and are appended explicitly, by availability, right below.
#
# Assets/ also stays excluded here: when development auto-cook is enabled,
# SwimEngine links Swim::AssetCompiler, which now embeds Assets' sources
# itself (see the AssetCompiler block above) -- compiling Assets/ into
# SwimEngine too would duplicate every symbol at link time. Whether Assets
# needs to be added directly to SwimEngine's own sources instead is decided
# below, once we know whether AssetCompiler will actually be linked.
file(GLOB_RECURSE SWIM_ENGINE_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Engine/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Engine/*.h
	${PROJECT_SOURCE_DIR}/Source/Engine/*.hpp
)
list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/Physics/")
list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/Renderer/RHI/Backends/")
list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Assets/")
# The precompiled header's own translation unit is compiled only with PCH enabled.
list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Utility/PCH\\.cpp$")
if(NOT SWIM_TEXT_DEPENDENCIES_AVAILABLE)
	list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/(Text|UI|UiInput|Renderer/UiRendering|Renderer/TextFeatures)/")
endif()
if(NOT SWIM_WITH_REPLAY_EDITOR)
	list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/Replay/(Runtime/|Edit|Replay([^T]|T[^y]))")
endif()
if(NOT SWIM_WITH_VIDEO_EXPORT)
	list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/Video/")
endif()
if(NOT SWIM_WITH_SHADER_LAB)
	list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/ShaderLab/")
endif()
if(NOT SWIM_WITH_TOOL_TRANSPORT)
	list(FILTER SWIM_ENGINE_SOURCES EXCLUDE REGEX "/Source/Engine/Systems/Tooling/Runtime/")
endif()

list(APPEND SWIM_ENGINE_SOURCES ${SWIM_PHYSICS_SOURCES})
if(SWIM_JOLT_BACKEND_AVAILABLE)
	list(APPEND SWIM_ENGINE_SOURCES ${SWIM_JOLT_BACKEND_SOURCES})
endif()
if(SWIM_PHYSX_BACKEND_AVAILABLE)
	list(APPEND SWIM_ENGINE_SOURCES ${SWIM_PHYSX_BACKEND_SOURCES})
endif()
if(SWIM_VULKAN_RHI_AVAILABLE)
	list(APPEND SWIM_ENGINE_SOURCES ${SWIM_VULKAN_RHI_SOURCES})
endif()
if(SWIM_D3D12_RHI_AVAILABLE)
	list(APPEND SWIM_ENGINE_SOURCES ${SWIM_D3D12_RHI_SOURCES})
endif()
# Streamline (DLSS, frame generation, Reflex) for either backend; stubs without the SDK.
if(SWIM_VULKAN_RHI_AVAILABLE OR SWIM_D3D12_RHI_AVAILABLE)
	file(GLOB SWIM_STREAMLINE_RHI_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RHI/Backends/Streamline/*.cpp
		${PROJECT_SOURCE_DIR}/Source/Engine/Systems/Renderer/RHI/Backends/Streamline/*.h
	)
	list(APPEND SWIM_ENGINE_SOURCES ${SWIM_STREAMLINE_RHI_SOURCES})
endif()

# The sandbox game: scenes, behaviours and UI panels (Source/Game).
file(GLOB_RECURSE SWIM_GAME_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Game/*.cpp
	${PROJECT_SOURCE_DIR}/Source/Game/*.h
	${PROJECT_SOURCE_DIR}/Source/Game/*.hpp
)

file(GLOB_RECURSE SWIM_SHADER_SOURCES
	${PROJECT_SOURCE_DIR}/Source/Shaders/*.slang
)

set_source_files_properties(${SWIM_SHADER_SOURCES} PROPERTIES HEADER_FILE_ONLY TRUE)

add_library(SwimEngineRuntime STATIC
	${SWIM_ENGINE_SOURCES}
	${SWIM_SHADER_SOURCES}
)
add_library(Swim::Engine ALIAS SwimEngineRuntime)
swim_set_solution_folder(SwimEngineRuntime "Engine")
set_property(TARGET SwimEngineRuntime PROPERTY EXPORT_COMPILE_COMMANDS ON)
target_compile_features(SwimEngineRuntime PUBLIC cxx_std_20)

# Exactly mirror the physical Source/... directory tree in generated Visual
# Studio filters, matching Tungsten's generated-solution workflow.
source_group(TREE ${PROJECT_SOURCE_DIR} FILES
	${SWIM_ENGINE_SOURCES}
	${SWIM_SHADER_SOURCES}
)

target_include_directories(SwimEngineRuntime
	PUBLIC
		${PROJECT_SOURCE_DIR}/Source
	PRIVATE
		${PROJECT_BINARY_DIR}/Generated
		${PROJECT_SOURCE_DIR}/Source/Engine/Utility
)

set(SWIM_DEV_ASSET_AUTOCOOK_ENABLED OFF)
if(SWIM_ENABLE_DEV_ASSET_AUTOCOOK AND TARGET SwimAssetCompiler)
	set(SWIM_DEV_ASSET_AUTOCOOK_ENABLED ON)
endif()

# Assets was excluded from SWIM_ENGINE_SOURCES above specifically to avoid a
# duplicate-symbol link error against Swim::AssetCompiler's embedded copy.
# When AssetCompiler is not going to be linked, the runtime needs its own
# compile of Assets instead.
if(NOT SWIM_DEV_ASSET_AUTOCOOK_ENABLED)
	target_sources(SwimEngineRuntime PRIVATE ${SWIM_ASSET_SOURCES})
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES ${SWIM_ASSET_SOURCES})
endif()

# Feature switches are public: engine headers and code that embeds the engine must
# see the same configuration the runtime was compiled with.
target_compile_definitions(SwimEngineRuntime
	PUBLIC
		$<$<CONFIG:Debug>:_SWIM_DEBUG>
		SWIM_ENABLE_PHYSX_BACKEND=$<BOOL:${SWIM_PHYSX_BACKEND_AVAILABLE}>
		SWIM_ENABLE_JOLT_BACKEND=$<BOOL:${SWIM_JOLT_BACKEND_AVAILABLE}>
		SWIM_MEMORY_USE_MIMALLOC=$<BOOL:${SWIM_MEMORY_USE_MIMALLOC}>
		SWIM_JOBS_USE_ENKITS=$<BOOL:${SWIM_JOBS_USE_ENKITS}>
		SWIM_SHIPPING=$<BOOL:${SWIM_SHIPPING}>
	PRIVATE
		UNICODE
		_UNICODE
		_CRT_SECURE_NO_WARNINGS
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
		$<$<PLATFORM_ID:Windows>:VK_USE_PLATFORM_WIN32_KHR>
		SWIM_ENABLE_DEV_ASSET_AUTOCOOK=$<BOOL:${SWIM_DEV_ASSET_AUTOCOOK_ENABLED}>
		$<$<NOT:$<BOOL:${SWIM_DEPLOY_ASSETS}>>:SWIM_DEVELOPMENT_ASSET_ROOT="${PROJECT_SOURCE_DIR}/Assets">
)
if(SWIM_VULKAN_RHI_AVAILABLE)
	target_compile_definitions(SwimEngineRuntime PRIVATE ${SWIM_VULKAN_RHI_PRIVATE_DEFINITIONS})
endif()
target_compile_definitions(SwimEngineRuntime PRIVATE SWIM_WITH_NVAPI=$<BOOL:${SWIM_NVAPI_AVAILABLE}>)
if(SWIM_NVAPI_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE SwimNvapi)
endif()
if(SWIM_D3D12_RHI_AVAILABLE)
	target_compile_definitions(SwimEngineRuntime PRIVATE ${SWIM_D3D12_RHI_PRIVATE_DEFINITIONS})
endif()

# Compile options shared by the runtime library and the sandbox executable.
function(swim_apply_engine_compile_options target)
	if(MSVC)
		target_compile_options(${target} PRIVATE
			/MP
			/utf-8
			/W3
			/sdl
			/permissive-
			/external:anglebrackets
			/external:W0
			/wd4100
			/wd4244
			/wd4702
			"$<$<CONFIG:Release>:/Oi>"
			"$<$<CONFIG:Release>:/Gy>"
		)
		if(SWIM_ENABLE_PCH AND CMAKE_GENERATOR MATCHES "^Visual Studio ")
			target_compile_options(${target} PRIVATE
				"$<$<COMPILE_LANGUAGE:CXX>:/Fp$(IntDir)cmake_pch.pch>"
			)
		endif()
		if(SWIM_WARNINGS_AS_ERRORS)
			target_compile_options(${target} PRIVATE /WX)
		endif()
	else()
		target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
		if(SWIM_WARNINGS_AS_ERRORS)
			target_compile_options(${target} PRIVATE -Werror)
		endif()
	endif()
	if(SWIM_ENABLE_PCH)
		target_precompile_headers(${target} PRIVATE
			"$<$<COMPILE_LANGUAGE:CXX>:${SWIM_ENGINE_SOURCE_DIR}/Source/Engine/Utility/PCH.h>"
		)
	endif()
endfunction()

swim_apply_engine_compile_options(SwimEngineRuntime)
if(SWIM_ENABLE_PCH)
	target_sources(SwimEngineRuntime PRIVATE ${PROJECT_SOURCE_DIR}/Source/Engine/Utility/PCH.cpp)
endif()

if(SWIM_DEV_ASSET_AUTOCOOK_ENABLED)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::AssetCompiler)
endif()

# The runtime ShaderLibrary reads Slang reflection sidecars through the shader
# tool library (reflection JSON -> RHI program interface); Slang itself is not linked.
if(TARGET SwimShaderCompiler)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::ShaderCompiler)
endif()

# glm, EnTT and spdlog appear in public engine headers. Everything else stays private;
# CMake still carries those static archives to the final link.
find_package(Threads REQUIRED)
target_link_libraries(SwimEngineRuntime
	PUBLIC
		glm::glm
		EnTT::EnTT
		spdlog::spdlog
	PRIVATE
		${SWIM_SDL3_TARGET}
		Swim::Mimalloc
		Swim::EnkiTS
		Threads::Threads
)

# The tool server's loopback HTTP transport (Systems/Tooling/Runtime).
if(WIN32 AND SWIM_WITH_TOOL_TRANSPORT)
	target_link_libraries(SwimEngineRuntime PRIVATE ws2_32)
endif()

if(SWIM_AUDIO_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::Miniaudio)
	target_compile_definitions(SwimEngineRuntime PRIVATE SWIM_AUDIO_MINIAUDIO=1)
endif()

if(SWIM_TEXT_DEPENDENCIES_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::TextDependencies)
endif()

# The film while the engine loads (Engine/Runtime/StartupFilm.cpp): libraries every Windows has.
if(WIN32 AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	target_link_libraries(SwimEngineRuntime PRIVATE d3d11 dxgi dcomp d2d1 dwrite mfuuid shlwapi ole32 oleaut32)
	target_compile_definitions(SwimEngineRuntime PRIVATE SWIM_STARTUP_FILM=1)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND SWIM_FFMPEG_DECODERS AND SWIM_AUDIO_AVAILABLE AND SWIM_TEXT_DEPENDENCIES_AVAILABLE)
	# X11 and Wayland are loaded at run time; SDL already needs the X11 headers.
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::FFmpeg ${CMAKE_DL_LIBS})
	target_compile_definitions(SwimEngineRuntime PRIVATE SWIM_STARTUP_FILM=1)
endif()

# Video export encoders (cmake/VideoDependencies.cmake).
if(SWIM_MEDIA_FOUNDATION_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE mfplat mfreadwrite mfuuid d3d11)
	target_compile_definitions(SwimEngineRuntime PRIVATE SWIM_VIDEO_MEDIA_FOUNDATION=1)
endif()
if(SWIM_FFMPEG_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::FFmpeg)
	target_compile_definitions(SwimEngineRuntime PRIVATE SWIM_VIDEO_FFMPEG=1)
endif()

if(SWIM_VULKAN_RHI_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE ${SWIM_VULKAN_RHI_PRIVATE_LIBS})
endif()
if(SWIM_D3D12_RHI_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE ${SWIM_D3D12_RHI_PRIVATE_LIBS})
endif()
if(SWIM_STREAMLINE_AVAILABLE AND (SWIM_VULKAN_RHI_AVAILABLE OR SWIM_D3D12_RHI_AVAILABLE))
	target_link_libraries(SwimEngineRuntime PRIVATE SwimStreamline wintrust crypt32)
endif()
if(SWIM_PHYSX_BACKEND_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::PhysX)
	if(TARGET SwimPhysXBuild)
		add_dependencies(SwimEngineRuntime SwimPhysXBuild)
	endif()
endif()
if(SWIM_JOLT_BACKEND_AVAILABLE)
	target_link_libraries(SwimEngineRuntime PRIVATE Swim::Jolt)
endif()

# Runtime shaders: the engine's staged set (Generated/Shaders/RuntimeSet) and the
# generated catalog header ShaderLibrary compiles against.
include(cmake/Shaders.cmake)
swim_define_runtime_shader_set()

# Prepares an executable that hosts the engine: the process-wide allocator override,
# the runtime shader set next to the executable and, for packaged runs, the engine
# assets. Call it once for every executable that links Swim::Engine.
function(swim_configure_engine_executable target)
	# The final process owns the general allocator override. On Windows Swim uses
	# the static /MT CRT, matching mimalloc's static override contract; the object
	# target is preferred over an archive so malloc/free/new/delete resolve here.
	if(TARGET mimalloc-obj AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
		target_sources(${target} PRIVATE $<TARGET_OBJECTS:mimalloc-obj>)
	endif()

	swim_configure_shaders(${target})

	# Machine-specific development paths (Key=Value) next to the executable; the engine
	# reads them at startup (Engine/Platform/DevPaths.h). Never shipped.
	if(NOT SWIM_DEPLOY_ASSETS)
		set(dev_paths "DevAudioRoot=${SWIM_DEV_AUDIO_ROOT}\n")
		if(TARGET SwimSlangCompiler)
			string(APPEND dev_paths "SlangCompiler=$<TARGET_FILE:SwimSlangCompiler>\nShaderSources=${SWIM_RUNTIME_SHADER_SOURCE_MANIFEST}\n")
			if(SWIM_SLANG_DXC_DIR)
				string(APPEND dev_paths "DxcDirectory=${SWIM_SLANG_DXC_DIR}\nDxilProfile=${SWIM_SLANG_DXIL_PROFILE}\n")
			endif()
		endif()
		file(GENERATE OUTPUT "$<TARGET_FILE_DIR:${target}>/DevPaths.cfg" CONTENT "${dev_paths}")
	endif()

	# Packaged runs get the pinned shader compiler beside the executable (ShaderCompiler/:
	# slangc, its libraries and standard module, dxcompiler and dxil), where
	# FindShaderCompiler looks when there is no DevPaths.cfg (the shader lab, tools).
	if(SWIM_DEPLOY_ASSETS AND SWIM_DEPLOY_SHADER_COMPILER AND SWIM_SLANGC_EXECUTABLE AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
		get_filename_component(slang_bin "${SWIM_SLANGC_EXECUTABLE}" DIRECTORY)
		# slang-llvm (CPU targets) and the language server are not needed for SPIR-V or DXIL.
		file(GLOB compiler_files LIST_DIRECTORIES false "${slang_bin}/slang*" "${slang_bin}/../lib/libslang*")
		list(FILTER compiler_files EXCLUDE REGEX "/(lib)?slang-llvm|/slangd|/slangi|\\.(pdb|lib|a)$")
		file(GLOB compiler_dirs LIST_DIRECTORIES true "${slang_bin}/slang-standard-module*")
		if(SWIM_SLANG_DXC_DIR)
			list(APPEND compiler_files "${SWIM_SLANG_DXC_DIR}/dxcompiler.dll" "${SWIM_SLANG_DXC_DIR}/dxil.dll")
		endif()
		set(compiler_out "$<TARGET_FILE_DIR:${target}>/ShaderCompiler")
		set(copy_dirs "")
		foreach(dir IN LISTS compiler_dirs)
			if(IS_DIRECTORY "${dir}")
				get_filename_component(dir_name "${dir}" NAME)
				list(APPEND copy_dirs COMMAND "${CMAKE_COMMAND}" -E copy_directory "${dir}" "${compiler_out}/${dir_name}")
			endif()
		endforeach()
		add_custom_command(TARGET ${target} POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${compiler_out}"
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${compiler_files} "${compiler_out}"
			${copy_dirs}
			VERBATIM
		)
	endif()

	# Streamline's signed runtime (DLSS, frame generation, Reflex) in Streamline/ beside the
	# executable, where the backends load it from; development and packaged runs alike.
	if(SWIM_STREAMLINE_AVAILABLE)
		set(sl_files "")
		set(sl_core_files "")
		set(sl_moved "")
		foreach(file IN LISTS SWIM_STREAMLINE_RUNTIME_FILES)
			if(EXISTS "${SWIM_STREAMLINE_BIN}/${file}")
				list(APPEND sl_files "${SWIM_STREAMLINE_BIN}/${file}")
				if(file IN_LIST SWIM_STREAMLINE_CORE_FILES)
					list(APPEND sl_core_files "${SWIM_STREAMLINE_BIN}/${file}")
				else()
					list(APPEND sl_moved "$<TARGET_FILE_DIR:${target}>/Streamline/${file}")
				endif()
			endif()
		endforeach()
		add_custom_command(TARGET ${target} POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/Streamline/Upscaling"
			COMMAND "${CMAKE_COMMAND}" -E rm -f ${sl_moved}
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${sl_core_files} "${SWIM_STREAMLINE_ROOT}/license.txt"
				"$<TARGET_FILE_DIR:${target}>/Streamline"
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${sl_files} "${SWIM_STREAMLINE_ROOT}/license.txt"
				"$<TARGET_FILE_DIR:${target}>/Streamline/Upscaling"
			VERBATIM
		)
	endif()

	# Loose development assets: the engine reads its repository Assets/ folder directly
	# (SWIM_DEVELOPMENT_ASSET_ROOT) and cooks into Assets/Cooked there, so nothing is
	# copied. SWIM_DEPLOY_ASSETS copies them next to the executable for a packaged run.
	if(SWIM_DEPLOY_ASSETS AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS AND EXISTS "${SWIM_ENGINE_SOURCE_DIR}/Assets")
		add_custom_command(TARGET ${target} POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_FILE_DIR:${target}>/Assets"
			COMMAND "${CMAKE_COMMAND}" -E copy_directory
				"${SWIM_ENGINE_SOURCE_DIR}/Assets"
				"$<TARGET_FILE_DIR:${target}>/Assets"
			VERBATIM
		)
	endif()
endfunction()

if(SWIM_BUILD_SANDBOX)
	# The sandbox's own programs, declared the way an application embedding the engine
	# declares them (after the engine's runtime set exists).
	swim_add_runtime_shader(BoxFieldGenerate SOURCE Source/Game/Shaders/BoxFieldCompute.slang DEFINES BOX_GENERATE=1)
	swim_add_runtime_shader(BoxFieldReset SOURCE Source/Game/Shaders/BoxFieldCompute.slang DEFINES BOX_RESET=1)
	swim_add_runtime_shader(BoxFieldCull SOURCE Source/Game/Shaders/BoxFieldCompute.slang)
	swim_add_runtime_shader(BoxFieldLateCull SOURCE Source/Game/Shaders/BoxFieldCompute.slang DEFINES BOX_LATE=1)
	swim_add_runtime_shader(BoxField SOURCE Source/Game/Shaders/BoxField.slang)
	swim_add_runtime_shader(BoxFieldDepth SOURCE Source/Game/Shaders/BoxField.slang DEFINES BOX_DEPTH_ONLY=1)
	swim_add_runtime_shader(BoxFieldShadow SOURCE Source/Game/Shaders/BoxField.slang DEFINES BOX_SHADOW=1)
	swim_add_runtime_shader(WaterDemo SOURCE Source/Game/Shaders/WaterDemo.slang)
	swim_add_runtime_shader(CullDemo SOURCE Source/Game/Shaders/CullDemo.slang)
	swim_add_runtime_shader(CullDemoDepth SOURCE Source/Game/Shaders/CullDemo.slang DEFINES CULL_DEMO_DEPTH=1)
	swim_add_runtime_shader(CullDemoShadow SOURCE Source/Game/Shaders/CullDemo.slang DEFINES CULL_DEMO_SHADOW=1)
	swim_add_runtime_shader(CullDemoXray SOURCE Source/Game/Shaders/CullDemo.slang DEFINES CULL_DEMO_XRAY=1)
	add_executable(SwimEngine
		Source/main.cpp
		${SWIM_GAME_SOURCES}
	)
	target_link_libraries(SwimEngine PRIVATE Swim::Engine)
	set_property(TARGET SwimEngine PROPERTY EXPORT_COMPILE_COMMANDS ON)
	set_target_properties(SwimEngine PROPERTIES
		OUTPUT_NAME "Swim Engine"
	)
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES
		${PROJECT_SOURCE_DIR}/Source/main.cpp
		${SWIM_GAME_SOURCES}
	)
	set_property(
		DIRECTORY ${PROJECT_SOURCE_DIR}
		PROPERTY VS_STARTUP_PROJECT SwimEngine
	)
	set_property(
		TARGET SwimEngine
		PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
	)
	target_include_directories(SwimEngine PRIVATE ${PROJECT_SOURCE_DIR}/Source/Engine/Utility)
	target_compile_definitions(SwimEngine PRIVATE
		_CONSOLE
		UNICODE
		_UNICODE
		_CRT_SECURE_NO_WARNINGS
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
	)
	swim_apply_engine_compile_options(SwimEngine)
	if(MSVC)
		target_link_options(SwimEngine PRIVATE
			/SUBSYSTEM:CONSOLE
			"$<$<CONFIG:Release>:/DEBUG:FULL>"
			"$<$<CONFIG:Release>:/OPT:REF>"
			"$<$<CONFIG:Release>:/OPT:ICF>"
		)
	endif()
	swim_configure_engine_executable(SwimEngine)

	# Takedown Rush's content inspector: an MCP server over stdio (tracks, cars, meshes).
	# Built on request: cmake --build --preset <preset> --target TakedownRushTools
	add_executable(TakedownRushTools EXCLUDE_FROM_ALL
		Source/Tools/RacingTools/RacingToolsMain.cpp
		Source/Game/Racing/CarBody.cpp
		Source/Game/Racing/SceneryTextures.cpp
		Source/Game/Racing/CarDamage.cpp
		Source/Game/Racing/CarModel.cpp
		Source/Engine/Systems/Renderer/Runtime/MeshDeform.cpp
		Source/Engine/Systems/Renderer/Runtime/SculptMesh.cpp
		Source/Game/MeshDetail.cpp
		Source/Game/Racing/FlatMesh.cpp
		Source/Game/Racing/RaceTypes.cpp
		Source/Game/Racing/RacingTextures.cpp
		Source/Game/Racing/RacingWork.cpp
		Source/Game/Racing/Track.cpp
		Source/Game/Racing/TrackMap.cpp
		Source/Game/Racing/CourseAudit.cpp
		Source/Game/Racing/ClipCheck.cpp
		Source/Game/Racing/FlickerCheck.cpp
		Source/Game/Racing/BoostMeterArt.cpp
		Source/Game/Racing/ZFightCheck.cpp
		Source/Game/Racing/DriveCheck.cpp
		Source/Game/Racing/CourseFile.cpp
		Source/Game/Racing/TrackLand.cpp
		Source/Game/Racing/TrackScenery.cpp
		Source/Game/Racing/SceneryProps.cpp
		Source/Game/Racing/SceneryLandmarks.cpp
		Source/Game/Racing/SetPieces.cpp
		Source/Game/Racing/SetPieceModels.cpp
		Source/Game/Racing/Tunnels.cpp
		Source/Game/Racing/Byways.cpp
		Source/Game/Racing/LocalPlaces.cpp
		Source/Game/Racing/SceneryLife.cpp
		Source/Game/Racing/RacingContent.cpp
	)
	target_link_libraries(TakedownRushTools PRIVATE Swim::Engine)
	target_compile_definitions(TakedownRushTools PRIVATE
		_CRT_SECURE_NO_WARNINGS
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
	)
	swim_apply_engine_compile_options(TakedownRushTools)
	swim_set_solution_folder(TakedownRushTools "Tools")

	# Cinema: the offline renderer that shoots the engine's films (Assets/Intro) from their
	# source: modelling, a liquid solver, a path tracer and sound. docs/Cinema.md.
	# Built on request: cmake --build --preset <preset> --target SwimCinema
	if(SWIM_WITH_VIDEO_EXPORT)
		# Its programs are its own: staged apart from the runtime set, SPIR-V only.
		set(SWIM_CINEMA_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/Generated/Shaders/Cinema")
		set(SWIM_CINEMA_SHADERS "")
		function(swim_add_cinema_shader name source)
			set(SWIM_SLANG_DXC_DIR "")
			swim_add_slang_program(${name}
				SOURCE "Source/Shaders/Slang/Cinema/${source}"
				OUTPUT_DIRECTORY "${SWIM_CINEMA_SHADER_DIR}"
				PROFILE spirv_1_5
				DEFINES ${ARGN}
			)
			set(SWIM_CINEMA_SHADERS ${SWIM_CINEMA_SHADERS} "${${name}_SPIRV}" "${${name}_REFLECTION}" PARENT_SCOPE)
		endfunction()
		foreach(pass IN ITEMS Clear:0 Mass:1 Momentum:2 Grid:3 Move:4 Snapshot:5 FieldClear:6 Splat:7 Smooth:8 Vertices:9 Triangles:10 Wet:11 Drops:12)
			string(REPLACE ":" ";" pass "${pass}")
			list(GET pass 0 pass_name)
			list(GET pass 1 pass_index)
			swim_add_cinema_shader(CinemaWater${pass_name} CinemaWater.slang CINEMA_PASS=${pass_index})
		endforeach()
		foreach(pass IN ITEMS Resolve:0 Haze:1 Variance:2 Denoise:3 BloomDown:4 BloomUp:5 Grade:6)
			string(REPLACE ":" ";" pass "${pass}")
			list(GET pass 0 pass_name)
			list(GET pass 1 pass_index)
			swim_add_cinema_shader(Cinema${pass_name} CinemaFinish.slang CINEMA_PASS=${pass_index})
		endforeach()
		swim_add_cinema_shader(CinemaTrace CinemaTrace.slang)
		swim_add_cinema_shader(CinemaClear CinemaClear.slang)
		add_custom_target(SwimCinemaShaders DEPENDS ${SWIM_CINEMA_SHADERS})
		swim_set_solution_folder(SwimCinemaShaders "Tools")
		file(GLOB_RECURSE SWIM_CINEMA_SOURCES "${PROJECT_SOURCE_DIR}/Source/Tools/Cinema/*.cpp" "${PROJECT_SOURCE_DIR}/Source/Tools/Cinema/*.h")
		add_executable(SwimCinema EXCLUDE_FROM_ALL ${SWIM_CINEMA_SOURCES})
		add_dependencies(SwimCinema SwimCinemaShaders)
		target_link_libraries(SwimCinema PRIVATE Swim::Engine)
		target_include_directories(SwimCinema PRIVATE ${PROJECT_SOURCE_DIR}/Source)
		target_compile_definitions(SwimCinema PRIVATE
			SWIM_CINEMA_SHADER_DIR="${SWIM_CINEMA_SHADER_DIR}"
			_CRT_SECURE_NO_WARNINGS
			$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
			$<$<PLATFORM_ID:Windows>:NOMINMAX>
		)
		swim_apply_engine_compile_options(SwimCinema)
		swim_set_solution_folder(SwimCinema "Tools")
	endif()
endif()

# The full configure has the widest dependency surface (EnTT, GLM, the physics
# backends and the runtime), so the single test program is defined last and
# picks up every suite group this configuration can build.
if(SWIM_BUILD_FOUNDATION_TESTS)
	swim_configure_tests()
endif()
