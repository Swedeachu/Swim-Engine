include_guard(GLOBAL)

# The project's side of the engine's package: included by Sdk/SwimEngineConfig.cmake, which says
# where everything is. Afterwards a project has swim_add_game and its relatives (SwimGame.cmake).

# Libraries of one Visual C++ generation (19.x) can be linked by the same or a newer compiler of
# it: Visual Studio takes the newest that is installed. Others must be the very same.
string(REGEX MATCH "^([A-Za-z]+) ([0-9]+)\\.([0-9.]+)$" _swim_engine_compiler "${SWIM_SDK_COMPILER}")
set(_swim_engine_compiler_id "${CMAKE_MATCH_1}")
set(_swim_engine_compiler_major "${CMAKE_MATCH_2}")
set(_swim_engine_compiler_version "${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL _swim_engine_compiler_id
	AND CMAKE_CXX_COMPILER_VERSION MATCHES "^${_swim_engine_compiler_major}\\."
	AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL _swim_engine_compiler_version)
elseif(NOT "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}" STREQUAL SWIM_SDK_COMPILER)
	message(FATAL_ERROR "The engine was built with ${SWIM_SDK_COMPILER} and this project with ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}: it must be the same, or a newer one of the same generation.")
endif()

# One configuration, the engine's: C++ classes of two different ones do not fit together.
if(CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_CONFIGURATION_TYPES "${SWIM_SDK_CONFIGURATION}" CACHE STRING "The engine's configuration" FORCE)
elseif(NOT CMAKE_BUILD_TYPE STREQUAL SWIM_SDK_CONFIGURATION)
	if(CMAKE_BUILD_TYPE)
		message(WARNING "The engine was built as ${SWIM_SDK_CONFIGURATION}, so that is what the project is built as.")
	endif()
	set(CMAKE_BUILD_TYPE "${SWIM_SDK_CONFIGURATION}" CACHE STRING "The engine's configuration" FORCE)
endif()

add_custom_target(SwimEngineId
	COMMAND "${SWIM_SDK_TOOL}" id --out "${SWIM_SDK_GENERATED}/SwimEngineId.h" ${SWIM_SDK_ID_TEXTS} "${SWIM_SDK_ENGINE_FOLDER}/Source/Engine"
	COMMAND "${SWIM_SDK_TOOL}" id --define SWIM_EDITOR_ID --out "${SWIM_SDK_GENERATED}/SwimEditorId.h" ${SWIM_SDK_EDITOR_HEADERS}
	BYPRODUCTS "${SWIM_SDK_GENERATED}/SwimEngineId.h" "${SWIM_SDK_GENERATED}/SwimEditorId.h"
	COMMENT "Engine id"
	VERBATIM
)
set_target_properties(SwimEngineId PROPERTIES FOLDER "Engine")
set(SWIM_SDK_DEPENDS SwimEngineId)

# What code that is linked with the engine is compiled with.
add_library(SwimSdkHeaders INTERFACE)
target_include_directories(SwimSdkHeaders SYSTEM INTERFACE "${SWIM_SDK_INCLUDE_DIRECTORIES}")
target_compile_definitions(SwimSdkHeaders INTERFACE "${SWIM_SDK_DEFINITIONS}")

# The engine as a library with everything it needs in turn. Its build knows that list best: CMake
# wrote down there what the player is linked with (its file API, asked for by ModuleSdk.cmake).
function(swim_sdk_find_engine_libraries result)
	file(GLOB player "${SWIM_SDK_BUILD_FOLDER}/.cmake/api/v1/reply/target-SwimPlayer-${SWIM_SDK_CONFIGURATION}-*.json")
	if(NOT player)
		message(FATAL_ERROR "The engine's build at ${SWIM_SDK_BUILD_FOLDER} says nothing of its player. Configure it again (with SWIM_BUILD_EDITOR) and build its target SwimEditor.")
	endif()
	list(GET player 0 player) # One: CMake clears away what is old.
	file(READ "${player}" player)
	string(JSON count LENGTH "${player}" link commandFragments)
	math(EXPR last "${count} - 1")
	set(libraries "")
	foreach(i RANGE ${last})
		string(JSON role GET "${player}" link commandFragments ${i} role)
		if(NOT role STREQUAL "libraries")
			continue()
		endif()
		string(JSON fragment GET "${player}" link commandFragments ${i} fragment)
		separate_arguments(fragment NATIVE_COMMAND "${fragment}")
		foreach(library IN LISTS fragment)
			# What the engine's build made is named from its folder; the rest are the system's.
			if(NOT library MATCHES "^-" AND EXISTS "${SWIM_SDK_BUILD_FOLDER}/${library}")
				cmake_path(ABSOLUTE_PATH library BASE_DIRECTORY "${SWIM_SDK_BUILD_FOLDER}" NORMALIZE)
			elseif(IS_ABSOLUTE "${library}" AND NOT EXISTS "${library}")
				message(FATAL_ERROR "The engine was built with ${library}, which is not there (any more). Configure and build the engine again.")
			endif()
			list(APPEND libraries "${library}")
		endforeach()
	endforeach()
	set(${result} "${libraries}" PARENT_SCOPE)
endfunction()

swim_sdk_find_engine_libraries(SWIM_SDK_ENGINE_LIBRARIES)
add_library(SwimSdkEngine INTERFACE)
target_link_libraries(SwimSdkEngine INTERFACE SwimSdkHeaders ${SWIM_SDK_ENGINE_LIBRARIES})

# Shaders: the engine's own compiler and settings.
set(SWIM_ENGINE_SOURCE_DIR "${SWIM_SDK_ENGINE_FOLDER}")
if(SWIM_SDK_SLANG_COMPILER)
	add_executable(SwimSlangCompiler IMPORTED GLOBAL)
	set_target_properties(SwimSlangCompiler PROPERTIES IMPORTED_LOCATION "${SWIM_SDK_SLANG_COMPILER}")
endif()
include("${SWIM_SDK_ENGINE_FOLDER}/cmake/SlangShaders.cmake")
# Read by the editor, which compiles a shader again when its file changes.
set(SWIM_RUNTIME_SHADER_SOURCE_MANIFEST "${CMAKE_SOURCE_DIR}/.swim/Binaries/Shaders.txt" CACHE INTERNAL "Shaders of this project")
set_property(GLOBAL PROPERTY SWIM_RUNTIME_SHADER_SOURCES_SCHEDULED TRUE)
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL swim_write_runtime_shader_sources) # Also without any: the last one may have gone.

include("${SWIM_SDK_ENGINE_FOLDER}/cmake/SwimGame.cmake")
