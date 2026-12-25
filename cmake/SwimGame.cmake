include_guard(GLOBAL)

# How a game project is built (docs/Editor.md, "Game code"). The CMakeLists.txt of a project says
# what its C++ is:
#
#   cmake_minimum_required(VERSION 3.25)
#   project(MyGame LANGUAGES CXX)
#   find_package(SwimEngine REQUIRED)
#   swim_add_game(MyGame SOURCES Source/MyGame.cpp)
#
# The name is also the one in SWIM_GAME(...) and in "Module" of the project file. That one call
# makes two things of the same sources:
#
#   MyGame          <project>/.swim/Binaries/MyGame.dll: loaded and reloaded by the editor
#   MyGameProgram   <project>/.swim/Binaries/MyGame.exe: the game and the engine in one
#                   program, which is what an export ships. Built when asked for.
#
# And, all of them optional:
#
#   swim_add_game_shader(MyGame Ring SOURCE Shaders/Ring.slang)   a program for ShaderLibrary
#   swim_add_game_tests(MyGame SOURCES Tests/MyGameTests.cpp)  MyGameTests
#   swim_add_game_tool(MyGame MyGameTools SOURCES Tools/Main.cpp)
#   swim_add_game_baker(MyGame SOURCES Tools/Bake/Main.cpp)
#
# An editor plugin (docs/Editor.md, "Plugins") has a CMakeLists.txt of its own with
#
#   swim_add_plugin(MyPlugin SOURCES Source/MyPlugin.cpp)
#
# Included by the engine's package (Sdk/SwimEngineConfig.cmake, written by cmake/ModuleSdk.cmake),
# which sets the SWIM_SDK_* variables. No project is part of the engine's own build.

# Where the engine's own files are, for what never leaves this machine (tools, plugins): with them
# a game's program runs without an export (Source/Player/main.cpp, "--project").
set(SWIM_SDK_PLACES
	SWIM_SDK_ASSETS="${SWIM_SDK_ENGINE_FOLDER}/Assets"
	SWIM_RUNTIME_SHADER_DIR="${SWIM_SDK_SHADERS}"
)

function(swim_sdk_apply_options target)
	target_compile_features(${target} PRIVATE cxx_std_20)
	target_compile_definitions(${target} PRIVATE
		_CRT_SECURE_NO_WARNINGS
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
		$<$<PLATFORM_ID:Windows>:UNICODE>
		$<$<PLATFORM_ID:Windows>:_UNICODE>
	)
	if(MSVC)
		target_compile_options(${target} PRIVATE /MP /utf-8 /W3 /permissive- /external:anglebrackets /external:W0 /wd4100 /wd4244)
	endif()
	add_dependencies(${target} ${SWIM_SDK_DEPENDS})
endfunction()

# What makes a library of a target that the editor loads: the engine's functions come from it.
function(swim_sdk_make_module name)
	swim_sdk_apply_options(${name})
	target_include_directories(${name} PRIVATE "${SWIM_SDK_GENERATED}")
	target_link_libraries(${name} PRIVATE SwimSdkHeaders)
	set_target_properties(${name} PROPERTIES
		PREFIX "${CMAKE_SHARED_LIBRARY_PREFIX}"
		SUFFIX "${CMAKE_SHARED_LIBRARY_SUFFIX}"
		LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_SOURCE_DIR}/.swim/Binaries>"
		CXX_VISIBILITY_PRESET hidden
	)
	if(MSVC)
		target_link_libraries(${name} PRIVATE "${SWIM_SDK_HOST_LIBRARY}" delayimp)
		target_link_options(${name} PRIVATE
			/DELAYLOAD:SwimHost.exe
			/IGNORE:4199 # The entry file refers to the program by delay loading alone.
			/DEBUG:FULL /OPT:REF /OPT:ICF /INCREMENTAL:NO
			"/PDBALTPATH:%_PDB%" # Symbols lie beside the copy that is loaded.
			"/PDB:$<1:${CMAKE_CURRENT_SOURCE_DIR}/.swim/Binaries/${name}.pdb>"
			"/IMPLIB:${CMAKE_CURRENT_BINARY_DIR}/${name}.lib"
		)
	endif()

	# The editor's own folder keeps itself out of version control.
	if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.swim/.gitignore")
		file(WRITE "${CMAKE_CURRENT_SOURCE_DIR}/.swim/.gitignore" "*\n")
	endif()
endfunction()

# Everything a finished program needs that a module gets from the editor.
function(swim_sdk_link_engine target)
	target_link_libraries(${target} PRIVATE SwimSdkEngine)
	target_sources(${target} PRIVATE ${SWIM_SDK_ALLOCATOR_OBJECTS})
	if(MSVC)
		target_link_options(${target} PRIVATE
			/DEBUG:FULL /OPT:REF /OPT:ICF /INCREMENTAL:NO
			/IGNORE:4099 # Symbols of third-party libraries that are not there.
			"/PDBALTPATH:%_PDB%"
		)
	endif()
	set_target_properties(${target} PROPERTIES
		RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_SOURCE_DIR}/.swim/Binaries>"
		PDB_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_SOURCE_DIR}/.swim/Binaries>"
		EXCLUDE_FROM_ALL TRUE
	)
endfunction()

function(swim_add_game name)
	cmake_parse_arguments(GAME "" "" "SOURCES;LIBRARIES" ${ARGN})
	if(NOT GAME_SOURCES)
		message(FATAL_ERROR "swim_add_game(${name}): SOURCES is missing")
	endif()

	# --- The game's code, compiled once for all of what follows.
	add_library(${name}Code OBJECT EXCLUDE_FROM_ALL ${GAME_SOURCES})
	swim_sdk_apply_options(${name}Code)
	target_include_directories(${name}Code PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source" "${SWIM_SDK_GENERATED}")
	target_link_libraries(${name}Code PUBLIC SwimSdkHeaders ${GAME_LIBRARIES})
	target_precompile_headers(${name}Code PRIVATE "<Engine/Systems/Project/GameModule.h>")

	# --- The module: the engine's functions come from the program that loads it.
	add_library(${name} MODULE "${SWIM_SDK_ENTRY}" $<TARGET_OBJECTS:${name}Code>)
	swim_sdk_make_module(${name})
	if(MSVC)
		# F5 in Visual Studio opens the project in the editor.
		set_target_properties(${name} PROPERTIES
			VS_DEBUGGER_COMMAND "${SWIM_SDK_EDITOR}"
			VS_DEBUGGER_COMMAND_ARGUMENTS "\"${CMAKE_CURRENT_SOURCE_DIR}\""
		)
		set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT ${name})
	endif()
	if(GAME_LIBRARIES)
		target_link_libraries(${name} PRIVATE ${GAME_LIBRARIES})
	endif()

	# --- The exported game: the same code and the engine in one program.
	add_executable(${name}Program EXCLUDE_FROM_ALL "${SWIM_SDK_PROGRAM_ENTRY}" $<TARGET_OBJECTS:${name}Code> ${SWIM_SDK_PLAYER_OBJECTS})
	swim_sdk_apply_options(${name}Program)
	target_include_directories(${name}Program PRIVATE "${SWIM_SDK_GENERATED}")
	swim_sdk_link_engine(${name}Program)
	set_target_properties(${name}Program PROPERTIES OUTPUT_NAME "${name}")
	if(GAME_LIBRARIES)
		target_link_libraries(${name}Program PRIVATE ${GAME_LIBRARIES})
	endif()
	if(MSVC)
		target_link_options(${name}Program PRIVATE
			/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup
			"/PDB:$<1:${CMAKE_CURRENT_SOURCE_DIR}/.swim/Binaries/${name}Program.pdb>" # The module has the other name.
		)
	endif()
	# The libraries' checks name their source files with the whole path: not in a shipped game.
	add_custom_command(TARGET ${name}Program POST_BUILD
		COMMAND "${SWIM_SDK_TOOL}" cut-paths --out "$<TARGET_FILE:${name}Program>" --text "${SWIM_SDK_ENGINE_FOLDER}" --text "${CMAKE_CURRENT_SOURCE_DIR}"
			--text "$ENV{USERPROFILE}" "$<TARGET_FILE:${name}Program>"
		VERBATIM
	)

	# All of the project, and its tests: for a build outside the editor (cmake/BuildProjects.cmake).
	add_custom_target(Everything DEPENDS ${name} ${name}Program)
	add_custom_target(RunTests)

	set(own_sources ${GAME_SOURCES})
	list(TRANSFORM own_sources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/" REGEX "^[^/:]+(/|$)")
	set(shown_sources "")
	foreach(source IN LISTS own_sources)
		cmake_path(IS_PREFIX CMAKE_CURRENT_SOURCE_DIR "${source}" NORMALIZE inside)
		if(inside)
			list(APPEND shown_sources "${source}")
		endif()
	endforeach()
	source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${shown_sources})
	set_property(GLOBAL PROPERTY USE_FOLDERS ON)
	set_target_properties(${name}Program PROPERTIES FOLDER "Program")

	# Plugins that have this game's code in them are built with it; the others are builds of their
	# own (see swim_add_plugin).
	file(GLOB manifests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Plugins/*/*.swimplugin")
	foreach(manifest IN LISTS manifests)
		file(READ "${manifest}" description)
		string(JSON needs ERROR_VARIABLE problem GET "${description}" NeedsGame)
		if(needs STREQUAL name)
			cmake_path(GET manifest PARENT_PATH folder)
			cmake_path(GET folder FILENAME plugin)
			set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
			add_subdirectory("${folder}" "${CMAKE_CURRENT_BINARY_DIR}/Plugins/${plugin}" EXCLUDE_FROM_ALL)
		endif()
	endforeach()
endfunction()

# An editor plugin: <its folder>/.swim/Binaries/<name>.dll, which the editor loads and reloads. One
# whose manifest has "NeedsGame" is linked with the code of that game, the same objects as the
# game itself, and is part of the project's build.
function(swim_add_plugin name)
	cmake_parse_arguments(PLUGIN "" "" "SOURCES;LIBRARIES" ${ARGN})
	if(NOT PLUGIN_SOURCES)
		message(FATAL_ERROR "swim_add_plugin(${name}): SOURCES is missing")
	endif()
	file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${name}.swimplugin" description)
	string(JSON needs ERROR_VARIABLE problem GET "${description}" NeedsGame)
	add_library(${name} MODULE ${PLUGIN_SOURCES} "${SWIM_SDK_ENTRY}")
	swim_sdk_make_module(${name})
	target_compile_definitions(${name} PRIVATE SWIM_EDITOR_PLUGIN ${SWIM_SDK_PLACES})
	target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")
	target_precompile_headers(${name} PRIVATE "<Editor/Plugin/EditorPlugin.h>")
	set_source_files_properties("${SWIM_SDK_ENTRY}" PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
	if(needs AND NOT needs MATCHES "NOTFOUND$")
		if(NOT TARGET ${needs}Code)
			message(FATAL_ERROR "swim_add_plugin(${name}): it needs the game ${needs}, so it is built with that project (its Plugins folder)")
		endif()
		target_sources(${name} PRIVATE $<TARGET_OBJECTS:${needs}Code>)
		target_link_libraries(${name} PRIVATE ${needs}Code)
	endif()
	if(PLUGIN_LIBRARIES)
		target_link_libraries(${name} PRIVATE ${PLUGIN_LIBRARIES})
	endif()
	if(TARGET Everything)
		add_dependencies(Everything ${name})
	endif()
	set_target_properties(${name} PROPERTIES FOLDER "Plugins")
endfunction()

# Compiles a Slang program of the game. The game loads it by `shader`, the same way as the
# engine's (RenderFeatureContext::Program). The editor takes over changes to the file while it runs, and
# an export packs it.
function(swim_add_game_shader name shader)
	cmake_parse_arguments(SHADER "" "SOURCE;ENTRY_POINT" "DEFINES;INCLUDE_DIRECTORIES" ${ARGN})
	if(NOT SHADER_SOURCE)
		message(FATAL_ERROR "swim_add_game_shader(${name} ${shader}): SOURCE is missing")
	endif()
	if(NOT shader MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		message(FATAL_ERROR "swim_add_game_shader(${name} ${shader}): that is not a name (letters, digits and _)")
	endif()
	if(shader IN_LIST SWIM_SDK_SHADER_NAMES)
		message(FATAL_ERROR "swim_add_game_shader(${name} ${shader}): the engine has a program of that name")
	endif()

	set(folder "${CMAKE_CURRENT_SOURCE_DIR}/.swim/Binaries/Shaders")
	cmake_path(ABSOLUTE_PATH SHADER_SOURCE BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
	swim_add_slang_program(Game${shader}
		SOURCE "${SHADER_SOURCE}"
		OUTPUT_DIRECTORY "${folder}"
		OUTPUT_NAME "${shader}"
		PROFILE spirv_1_5
		ENTRY_POINT "${SHADER_ENTRY_POINT}"
		INCLUDE_DIRECTORIES "${SWIM_ENGINE_SOURCE_DIR}/Source/Shaders/Slang" ${SHADER_INCLUDE_DIRECTORIES}
		DEFINES ${SHADER_DEFINES}
	)
	add_custom_target(${name}Shader${shader} DEPENDS "${Game${shader}_SPIRV}" "${Game${shader}_REFLECTION}" ${Game${shader}_DXIL} ${Game${shader}_DXIL_REFLECTION} SOURCES "${SHADER_SOURCE}")
	set_target_properties(${name}Shader${shader} PROPERTIES FOLDER "Shaders")
	foreach(user IN ITEMS ${name} ${name}Program)
		add_dependencies(${user} ${name}Shader${shader})
	endforeach()
	swim_record_runtime_shader_source("${shader}" "${SHADER_SOURCE}" "${SHADER_ENTRY_POINT}" "${SHADER_INCLUDE_DIRECTORIES}" "${SHADER_DEFINES}" "${Game${shader}_DEPFILE}")
endfunction()

# Tests of a project, with the engine's test program around them (Tests/Framework/Test.h).
# SWIM_PROJECT_FOLDER is the project's folder.
function(swim_add_game_tests name)
	cmake_parse_arguments(TESTS "" "" "SOURCES;LIBRARIES;DEFINITIONS" ${ARGN})
	add_executable(${name}Tests EXCLUDE_FROM_ALL ${TESTS_SOURCES} ${SWIM_SDK_TEST_SOURCES} $<TARGET_OBJECTS:${name}Code>)
	swim_sdk_apply_options(${name}Tests)
	target_link_libraries(${name}Tests PRIVATE SwimSdkHeaders ${TESTS_LIBRARIES})
	target_include_directories(${name}Tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source" "${CMAKE_CURRENT_SOURCE_DIR}" "${SWIM_SDK_GENERATED}")
	target_compile_definitions(${name}Tests PRIVATE
		SWIM_PROJECT_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}"
		SWIM_RUNTIME_SHADER_DIR="${SWIM_SDK_SHADERS}"
		${TESTS_DEFINITIONS}
	)
	swim_sdk_link_engine(${name}Tests)
	add_dependencies(Everything ${name}Tests)
	add_custom_target(Run${name}Tests COMMAND ${name}Tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" USES_TERMINAL)
	add_dependencies(RunTests Run${name}Tests)
	set_target_properties(${name}Tests PROPERTIES FOLDER "Tests")
endfunction()

# A program of a project for the people who make it: it has the game's code and the engine in it.
function(swim_add_game_tool name tool)
	cmake_parse_arguments(TOOL "" "" "SOURCES;LIBRARIES" ${ARGN})
	add_executable(${tool} EXCLUDE_FROM_ALL ${TOOL_SOURCES} $<TARGET_OBJECTS:${name}Code>)
	swim_sdk_apply_options(${tool})
	target_link_libraries(${tool} PRIVATE SwimSdkHeaders ${TOOL_LIBRARIES})
	target_include_directories(${tool} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source" "${CMAKE_CURRENT_SOURCE_DIR}" "${SWIM_SDK_GENERATED}")
	target_compile_definitions(${tool} PRIVATE SWIM_PROJECT_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}" ${SWIM_SDK_PLACES})
	swim_sdk_link_engine(${tool})
	add_dependencies(Everything ${tool})
	set_target_properties(${tool} PROPERTIES FOLDER "Tools")
endfunction()

# MyGameBaker, the program that makes the project's own assets: models, pictures and sounds that
# code works out once, as files in Assets (Source/Tools/AssetBaker/AssetBaker.h, docs/Baking.md).
# SOURCES have the function Bake. None of it is in the game.
function(swim_add_game_baker name)
	cmake_parse_arguments(BAKER "" "" "SOURCES;LIBRARIES" ${ARGN})
	swim_add_game_tool(${name} ${name}Baker
		SOURCES ${BAKER_SOURCES}
			"${SWIM_SDK_ENGINE_FOLDER}/Source/Tools/AssetBaker/AssetBaker.cpp"
			"${SWIM_SDK_ENGINE_FOLDER}/Source/Tools/AssetBaker/BakerEntry.cpp"
		LIBRARIES ${BAKER_LIBRARIES}
	)
endfunction()
