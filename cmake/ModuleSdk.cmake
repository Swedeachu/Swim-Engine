include_guard(GLOBAL)

# What game modules are built with (docs/Editor.md, "Game code"): the list of the engine's
# functions that programs export and modules import, the engine's id, and the Sdk folder with a
# CMake package for projects anywhere. None of it changes the engine's library or Swim Engine.

set(SWIM_SDK_FOLDER "${PROJECT_BINARY_DIR}/Sdk")
set(SWIM_SDK_GENERATED "${SWIM_SDK_FOLDER}/include")
set(SWIM_SDK_ENTRY "${PROJECT_SOURCE_DIR}/Source/Sdk/ModuleEntry.cpp")

add_executable(SwimModuleSdk "${PROJECT_SOURCE_DIR}/Source/Tools/ModuleSdk/ModuleSdkMain.cpp")
target_compile_features(SwimModuleSdk PRIVATE cxx_std_20)
swim_set_solution_folder(SwimModuleSdk "${SWIM_SOLUTION_FOLDER_TOOLS}")

# Compiled once with everything a module sees: a check of the entry file, and the place its
# include folders and definitions are read from.
add_library(SwimGameSdk OBJECT "${SWIM_SDK_ENTRY}")
target_link_libraries(SwimGameSdk PRIVATE Swim::Engine)
target_include_directories(SwimGameSdk PRIVATE "${SWIM_SDK_GENERATED}")
target_compile_definitions(SwimGameSdk PRIVATE
	_CRT_SECURE_NO_WARNINGS
	$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
	$<$<PLATFORM_ID:Windows>:NOMINMAX>
	$<$<PLATFORM_ID:Windows>:UNICODE>
	$<$<PLATFORM_ID:Windows>:_UNICODE>
)
if(MSVC)
	target_compile_options(SwimGameSdk PRIVATE /utf-8 /permissive-)
endif()
swim_set_solution_folder(SwimGameSdk "Engine")
set(SWIM_SDK_INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:SwimGameSdk,INCLUDE_DIRECTORIES>")
set(SWIM_SDK_DEFINITIONS "$<TARGET_PROPERTY:SwimGameSdk,COMPILE_DEFINITIONS>")

# The id is made again on every build, here and in every project: a header that changed after
# the program was built must not go unnoticed. The file changes only with the id.
set(SWIM_SDK_ID_COMMAND
	id --out "${SWIM_SDK_GENERATED}/SwimEngineId.h"
	--text "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} $<CONFIG>"
	--text "$<JOIN:${SWIM_SDK_DEFINITIONS}, >"
	"${PROJECT_SOURCE_DIR}/Source/Engine"
)
# What editor plugins see beside the engine (Editor/Plugin/EditorPlugin.h).
set(SWIM_SDK_EDITOR_HEADERS "${PROJECT_SOURCE_DIR}/Source/Editor/Core" "${PROJECT_SOURCE_DIR}/Source/Editor/Ui" "${PROJECT_SOURCE_DIR}/Source/Editor/Plugin")
add_custom_target(SwimEngineId
	COMMAND SwimModuleSdk ${SWIM_SDK_ID_COMMAND}
	COMMAND SwimModuleSdk id --define SWIM_EDITOR_ID --out "${SWIM_SDK_GENERATED}/SwimEditorId.h" ${SWIM_SDK_EDITOR_HEADERS}
	BYPRODUCTS "${SWIM_SDK_GENERATED}/SwimEngineId.h" "${SWIM_SDK_GENERATED}/SwimEditorId.h"
	COMMENT "Engine id"
	VERBATIM
)
swim_set_solution_folder(SwimEngineId "${SWIM_SOLUTION_FOLDER_TOOLS}")
add_dependencies(SwimGameSdk SwimEngineId)
set(SWIM_SDK_DEPENDS SwimEngineId)

# The part of the editor that its plugins use as well: documents, undo, the interface's controls.
file(GLOB SWIM_EDITOR_CORE_SOURCES CONFIGURE_DEPENDS
	"${PROJECT_SOURCE_DIR}/Source/Editor/Core/*.cpp" "${PROJECT_SOURCE_DIR}/Source/Editor/Core/*.h"
	"${PROJECT_SOURCE_DIR}/Source/Editor/Ui/*.cpp" "${PROJECT_SOURCE_DIR}/Source/Editor/Ui/*.h"
	"${PROJECT_SOURCE_DIR}/Source/Editor/Plugin/*.h"
)
add_library(SwimEditorCore STATIC ${SWIM_EDITOR_CORE_SOURCES})
target_link_libraries(SwimEditorCore PUBLIC Swim::Engine)
target_include_directories(SwimEditorCore PRIVATE "${PROJECT_SOURCE_DIR}/Source/Engine/Utility")
target_compile_definitions(SwimEditorCore PRIVATE
	UNICODE
	_UNICODE
	_CRT_SECURE_NO_WARNINGS
	$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
	$<$<PLATFORM_ID:Windows>:NOMINMAX>
)
swim_apply_engine_compile_options(SwimEditorCore)
swim_set_solution_folder(SwimEditorCore "Engine")

if(MSVC)
	set(SWIM_SDK_EXPORTS "${SWIM_SDK_FOLDER}/SwimHost.def")
	set(SWIM_SDK_HOST_LIBRARY "${SWIM_SDK_FOLDER}/SwimHost.lib")
	set(export_libraries "$<TARGET_FILE:SwimEngineRuntime>" "$<TARGET_FILE:spdlog::spdlog>" "$<TARGET_FILE:SwimEditorCore>")
	if(TARGET SwimAssetCompiler AND SWIM_DEV_ASSET_AUTOCOOK_ENABLED)
		list(APPEND export_libraries "$<TARGET_FILE:SwimAssetCompiler>") # Holds Engine/Assets.
	endif()
	add_custom_command(
		OUTPUT "${SWIM_SDK_EXPORTS}" "${SWIM_SDK_HOST_LIBRARY}"
		BYPRODUCTS "${SWIM_SDK_FOLDER}/SwimHost.exp"
		COMMAND SwimModuleSdk exports --out "${SWIM_SDK_EXPORTS}"
			--extra SwimHostAllocate --extra SwimHostFree ${export_libraries}
		COMMAND "${CMAKE_AR}" /NOLOGO /MACHINE:X64 "/DEF:${SWIM_SDK_EXPORTS}" "/OUT:${SWIM_SDK_HOST_LIBRARY}"
		DEPENDS SwimModuleSdk ${export_libraries}
		COMMENT "Listing the engine's functions for game modules"
		VERBATIM
	)
	add_custom_target(SwimHostLibrary DEPENDS "${SWIM_SDK_EXPORTS}" "${SWIM_SDK_HOST_LIBRARY}")
	swim_set_solution_folder(SwimHostLibrary "${SWIM_SOLUTION_FOLDER_TOOLS}")
	list(APPEND SWIM_SDK_DEPENDS SwimHostLibrary)
endif()

# Makes a program that loads game modules.
function(swim_host_games target)
	target_sources(${target} PRIVATE
		"${PROJECT_SOURCE_DIR}/Source/Host/ModuleCheck.cpp"
		"${PROJECT_SOURCE_DIR}/Source/Host/ModuleHost.cpp"
		"${PROJECT_SOURCE_DIR}/Source/Host/ModuleHost.h"
	)
	target_include_directories(${target} PRIVATE "${SWIM_SDK_GENERATED}")
	add_dependencies(${target} ${SWIM_SDK_DEPENDS})
	if(MSVC)
		target_link_options(${target} PRIVATE "/DEF:${SWIM_SDK_EXPORTS}" "/IMPLIB:${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.imports.lib")
		set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${SWIM_SDK_EXPORTS}")
	else()
		set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON)
	endif()
endfunction()

# What an exported game is made of beside the project's code and the engine: the player.
file(GLOB SWIM_PLAYER_SOURCES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/Source/Player/*.cpp" "${PROJECT_SOURCE_DIR}/Source/Player/*.h")
set(SWIM_PLAYER_LINKED_SOURCES ${SWIM_PLAYER_SOURCES})
list(FILTER SWIM_PLAYER_LINKED_SOURCES EXCLUDE REGEX "/NoGame\\.cpp$")
add_library(SwimPlayerObjects OBJECT ${SWIM_PLAYER_LINKED_SOURCES}
	"${PROJECT_SOURCE_DIR}/Source/Host/ModuleCheck.cpp"
)
target_link_libraries(SwimPlayerObjects PRIVATE Swim::Engine)
target_include_directories(SwimPlayerObjects PRIVATE "${SWIM_SDK_GENERATED}" "${PROJECT_SOURCE_DIR}/Source/Engine/Utility")
target_compile_definitions(SwimPlayerObjects PRIVATE
	UNICODE
	_UNICODE
	_CRT_SECURE_NO_WARNINGS
	$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
	$<$<PLATFORM_ID:Windows>:NOMINMAX>
)
swim_apply_engine_compile_options(SwimPlayerObjects)
swim_set_solution_folder(SwimPlayerObjects "Engine")
add_dependencies(SwimPlayerObjects ${SWIM_SDK_DEPENDS})
set(SWIM_SDK_ALLOCATOR "")
if(TARGET mimalloc-obj AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(SWIM_SDK_ALLOCATOR "$<TARGET_OBJECTS:mimalloc-obj>")
endif()

# CMake writes down what the player is linked with (.cmake/api/v1/reply), and projects read it there.
if(COMMAND cmake_file_api)
	cmake_file_api(QUERY API_VERSION 1 CODEMODEL 2)
else() # Before CMake 3.27 it counts from the next configure on.
	file(TOUCH "${CMAKE_BINARY_DIR}/.cmake/api/v1/query/codemodel-v2")
endif()

set(SWIM_SDK_SLANG "")
if(TARGET SwimSlangCompiler)
	set(SWIM_SDK_SLANG "$<TARGET_FILE:SwimSlangCompiler>")
endif()
get_property(SWIM_SDK_SHADER_NAMES GLOBAL PROPERTY SWIM_RUNTIME_SHADER_NAMES)

# The package. Projects find it with -DSwimEngine_DIR=<Sdk>, which the editor passes.
file(GENERATE OUTPUT "${SWIM_SDK_FOLDER}/SwimEngineConfig.cmake" CONTENT "\
# Written by the engine's build (cmake/ModuleSdk.cmake). Belongs to that build: another compiler
# or configuration cannot use it.
set(SWIM_SDK_ENGINE_FOLDER \"${PROJECT_SOURCE_DIR}\")
set(SWIM_SDK_BUILD_FOLDER \"${CMAKE_BINARY_DIR}\")
set(SWIM_SDK_CONFIGURATION \"$<CONFIG>\")
set(SWIM_SDK_COMPILER \"${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}\")
set(SWIM_SDK_GENERATED \"\${CMAKE_BINARY_DIR}/SwimSdk\")
set(SWIM_SDK_INCLUDE_DIRECTORIES \"${SWIM_SDK_INCLUDE_DIRECTORIES}\")
set(SWIM_SDK_DEFINITIONS \"${SWIM_SDK_DEFINITIONS}\")
set(SWIM_SDK_ENTRY \"${SWIM_SDK_ENTRY}\")
set(SWIM_SDK_PROGRAM_ENTRY \"${PROJECT_SOURCE_DIR}/Source/Sdk/ProgramEntry.cpp\")
set(SWIM_SDK_HOST_LIBRARY \"${SWIM_SDK_HOST_LIBRARY}\")
set(SWIM_SDK_PLAYER_OBJECTS \"$<TARGET_OBJECTS:SwimPlayerObjects>\")
set(SWIM_SDK_ALLOCATOR_OBJECTS \"${SWIM_SDK_ALLOCATOR}\")
set(SWIM_SDK_TOOL \"$<TARGET_FILE:SwimModuleSdk>\")
set(SWIM_SDK_EDITOR \"$<TARGET_FILE:SwimEditor>\")
set(SWIM_SDK_EDITOR_HEADERS \"${SWIM_SDK_EDITOR_HEADERS}\")
set(SWIM_SDK_ID_TEXTS --text \"${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} $<CONFIG>\" --text \"$<JOIN:${SWIM_SDK_DEFINITIONS}, >\")
set(SWIM_SDK_TEST_SOURCES
	\"${PROJECT_SOURCE_DIR}/Source/Tests/Framework/Test.cpp\"
	\"${PROJECT_SOURCE_DIR}/Source/Tests/Framework/TestRunner.cpp\"
	\"${PROJECT_SOURCE_DIR}/Source/Tests/Framework/TestMain.cpp\")
set(SWIM_SDK_SHADERS \"${SWIM_RUNTIME_SHADER_DIR}\")
set(SWIM_SDK_SHADER_NAMES \"${SWIM_SDK_SHADER_NAMES}\")
set(SWIM_SDK_SLANG_COMPILER \"${SWIM_SDK_SLANG}\")
set(SWIM_SLANG_DXC_DIR \"${SWIM_SLANG_DXC_DIR}\")
set(SWIM_SLANG_DXIL_PROFILE \"${SWIM_SLANG_DXIL_PROFILE}\")
set(SWIM_SHADER_DEBUG_INFO \"${SWIM_SHADER_DEBUG_INFO}\")
set(CMAKE_MSVC_RUNTIME_LIBRARY \"${CMAKE_MSVC_RUNTIME_LIBRARY}\")
include(\"${PROJECT_SOURCE_DIR}/cmake/SwimSdk.cmake\")
" CONDITION "$<OR:$<NOT:$<BOOL:${CMAKE_CONFIGURATION_TYPES}>>,$<CONFIG:Release>>")

# What the editor builds projects with: the same programs as the engine's.
file(GENERATE OUTPUT "${SWIM_SDK_FOLDER}/SwimSdk.json" CONTENT "\
{
  \"CMake\": \"${CMAKE_COMMAND}\",
  \"Ninja\": \"$<$<STREQUAL:${CMAKE_GENERATOR},Ninja>:${CMAKE_MAKE_PROGRAM}>\",
  \"Compiler\": \"${CMAKE_CXX_COMPILER}\",
  \"Configuration\": \"$<CONFIG>\"
}
" CONDITION "$<OR:$<NOT:$<BOOL:${CMAKE_CONFIGURATION_TYPES}>>,$<CONFIG:Release>>")
