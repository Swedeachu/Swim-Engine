# Builds every project under Projects/ and runs its tests, each as a build of its own, the way the
# editor does (the same build folder: <project>/.swim/Build):
#
#   cmake --build --preset windows-release --target SwimProjects
#   cmake -DSDK=<build>/Sdk [-DPROJECT=<name>] [-DTESTS=OFF] -P cmake/BuildProjects.cmake
#
# In a shell that has the compiler. The engine's build must be up to date.

cmake_minimum_required(VERSION 3.25)

if(NOT EXISTS "${SDK}/SwimSdk.json")
	message(FATAL_ERROR "Say where the engine's package is: -DSDK=<build folder>/Sdk")
endif()
file(READ "${SDK}/SwimSdk.json" tools)
foreach(key IN ITEMS Ninja Compiler Configuration)
	string(JSON ${key} GET "${tools}" ${key})
endforeach()
if(NOT Ninja)
	set(Ninja ninja)
endif()

file(GLOB lists "${CMAKE_CURRENT_LIST_DIR}/../Projects/*/CMakeLists.txt")
set(failed "")
foreach(list IN LISTS lists)
	cmake_path(GET list PARENT_PATH folder)
	cmake_path(NORMAL_PATH folder)
	cmake_path(GET folder FILENAME name)
	if(PROJECT AND NOT PROJECT STREQUAL name)
		continue()
	endif()
	message(STATUS "${name}")
	execute_process(COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${folder}" -B "${folder}/.swim/Build" "-DCMAKE_BUILD_TYPE=${Configuration}"
		"-DCMAKE_MAKE_PROGRAM=${Ninja}" "-DCMAKE_CXX_COMPILER=${Compiler}" "-DSwimEngine_DIR=${SDK}" RESULT_VARIABLE result)
	if(result EQUAL 0)
		execute_process(COMMAND "${CMAKE_COMMAND}" --build "${folder}/.swim/Build" --target Everything RESULT_VARIABLE result)
	endif()
	if(result EQUAL 0 AND NOT (DEFINED TESTS AND NOT TESTS))
		execute_process(COMMAND "${CMAKE_COMMAND}" --build "${folder}/.swim/Build" --target RunTests RESULT_VARIABLE result)
	endif()
	if(NOT result EQUAL 0)
		list(APPEND failed ${name})
	endif()
endforeach()
if(failed)
	message(FATAL_ERROR "Not built, or tests failed: ${failed}")
endif()
