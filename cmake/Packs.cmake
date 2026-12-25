include_guard(GLOBAL)

# Packs (Engine/IO/Pack.h): files bundled into one read-only, LZ-compressed blob at build time,
# written beside the executable (<exe dir>/*.swpk, mounted at startup) or compiled into a
# target. The engine packs its runtime shaders this way (cmake/Shaders.cmake); a host packs
# its own shaders and assets with the same call:
#
#   swim_add_pack(<name>
#       [OUTPUT <file.swpk>]                  write the pack (e.g. $<TARGET_FILE_DIR:App>/App.swpk)
#       [EMBED <target> [FUNCTION <ns::Name>]] compile it into <target>; FUNCTION: mounted when
#                                              that function is first called (needed when <target>
#                                              is a static library), else at static initialization
#       [FILES <pack name>=<path>...]         explicit files (rebuilt when they change)
#       [DIRECTORIES <folder> <prefix>...]    whole folders (re-scanned on every build)
#       [RAW_EXTENSIONS <.ext>...]            stored uncompressed
#       [DEPENDS <targets or files>...])
#
# Pack names are relative paths with '/' separators; runtime shaders live under
# Shaders/Runtime/. Defines the target <name>Pack.

if(NOT TARGET SwimPack)
	add_executable(SwimPack
		"${SWIM_ENGINE_SOURCE_DIR}/Source/Tools/Pack/PackMain.cpp"
		"${SWIM_ENGINE_SOURCE_DIR}/Source/Engine/IO/Pack.cpp"
		"${SWIM_ENGINE_SOURCE_DIR}/Source/Engine/IO/Lz.cpp"
		"${SWIM_ENGINE_SOURCE_DIR}/Source/Engine/Platform/MappedFile.cpp"
	)
	target_include_directories(SwimPack PRIVATE "${SWIM_ENGINE_SOURCE_DIR}/Source")
	target_compile_features(SwimPack PRIVATE cxx_std_20)
	if(COMMAND swim_set_solution_folder)
		swim_set_solution_folder(SwimPack "${SWIM_SOLUTION_FOLDER_TOOLS}")
	endif()
endif()

function(swim_add_pack name)
	cmake_parse_arguments(PACK "" "OUTPUT;EMBED;FUNCTION" "FILES;DIRECTORIES;RAW_EXTENSIONS;DEPENDS" ${ARGN})
	if(NOT PACK_OUTPUT AND NOT PACK_EMBED)
		message(FATAL_ERROR "swim_add_pack(${name}) needs OUTPUT or EMBED")
	endif()

	set(generated "${CMAKE_CURRENT_BINARY_DIR}/Generated/Packs")
	set(arguments "")
	set(outputs "")
	set(inputs "")

	if(PACK_FILES)
		set(list_content "")
		foreach(entry IN LISTS PACK_FILES)
			string(FIND "${entry}" "=" split)
			if(split LESS 1)
				message(FATAL_ERROR "swim_add_pack(${name}): FILES entries are <pack name>=<path>, got ${entry}")
			endif()
			string(SUBSTRING "${entry}" 0 ${split} pack_name)
			math(EXPR split "${split} + 1")
			string(SUBSTRING "${entry}" ${split} -1 path)
			string(APPEND list_content "${pack_name}\t${path}\n")
			list(APPEND inputs "${path}")
		endforeach()
		set(list_file "${generated}/${name}.files.txt")
		file(GENERATE OUTPUT "${list_file}" CONTENT "${list_content}")
		list(APPEND arguments --list "${list_file}")
		list(APPEND inputs "${list_file}")
	endif()

	list(LENGTH PACK_DIRECTORIES directory_count)
	math(EXPR odd "${directory_count} % 2")
	if(odd)
		message(FATAL_ERROR "swim_add_pack(${name}): DIRECTORIES takes <folder> <prefix> pairs")
	endif()
	while(PACK_DIRECTORIES)
		list(POP_FRONT PACK_DIRECTORIES folder prefix)
		list(APPEND arguments --dir "${folder}" "${prefix}")
	endwhile()

	foreach(extension IN LISTS PACK_RAW_EXTENSIONS)
		list(APPEND arguments --raw "${extension}")
	endforeach()

	if(PACK_OUTPUT)
		list(APPEND arguments --out "${PACK_OUTPUT}")
		list(APPEND outputs "${PACK_OUTPUT}")
	endif()

	if(PACK_EMBED)
		set(embed_source "${generated}/${name}.embedded.cpp")
		list(APPEND arguments --embed "${embed_source}" --label "${name}")
		if(PACK_FUNCTION)
			list(APPEND arguments --function "${PACK_FUNCTION}")
		endif()
		list(APPEND outputs "${embed_source}")
	endif()

	if(directory_count GREATER 0)
		# Folders are re-scanned every build; SwimPack rewrites outputs only when they change.
		add_custom_target(${name}Pack
			COMMAND SwimPack ${arguments}
			BYPRODUCTS ${outputs}
			DEPENDS SwimPack ${inputs} ${PACK_DEPENDS}
			COMMENT "Packing ${name}"
			VERBATIM
		)
	else()
		add_custom_command(
			OUTPUT ${outputs}
			COMMAND SwimPack ${arguments}
			DEPENDS SwimPack ${inputs} ${PACK_DEPENDS}
			COMMENT "Packing ${name}"
			VERBATIM
		)
		add_custom_target(${name}Pack DEPENDS ${outputs})
	endif()
	if(COMMAND swim_set_solution_folder)
		swim_set_solution_folder(${name}Pack "${SWIM_SOLUTION_FOLDER_TOOLS}")
	endif()

	if(PACK_EMBED)
		set_source_files_properties("${embed_source}" PROPERTIES GENERATED TRUE SKIP_PRECOMPILE_HEADERS ON)
		target_sources(${PACK_EMBED} PRIVATE "${embed_source}")
		add_dependencies(${PACK_EMBED} ${name}Pack)
	endif()
endfunction()
