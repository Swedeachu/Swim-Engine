include_guard(GLOBAL)

# The engine's runtime shader set (Phase 23). Every program the FrameRenderer loads
# is compiled once by swim_add_slang_program (CMakeLists.txt, next to the native
# smokes that validate the same programs) and staged here under its runtime name:
#
#   ${SWIM_ENGINE_BINARY_DIR}/Generated/Shaders/RuntimeSet/<Name>.spv
#   ${SWIM_ENGINE_BINARY_DIR}/Generated/Shaders/RuntimeSet/<Name>.reflection.json
#   ${SWIM_ENGINE_BINARY_DIR}/Generated/Shaders/RuntimeSet/<Name>.dxil[.reflection.json] (Direct3D 12)
#
# swim_configure_shaders(<executable>) deploys the directory as <exe dir>/Shaders/Runtime
# (ShaderLibrary's default root) for the sandbox and for any project embedding the
# engine; SwimTests reads it through SWIM_RUNTIME_SHADER_DIR. The retired
# Vulkan/OpenGL legacy shader groups are archived under Deprecated/Shaders.
#
# Shipping: SWIM_EMBED_RUNTIME_SHADERS packs the set (cmake/Packs.cmake) and compiles it into
# the engine library, so nothing is deployed; a host's own runtime shaders (added after the
# set) are packed into its executable by swim_configure_shaders. The pack holds the bytecode
# of the backends in SWIM_SHADER_PACK_BACKENDS (spirv: .spv, dxil: .dxil + .dxil.reflection.json,
# metal: .metallib + .metallib.reflection.json, reserved) and the shared .reflection.json.
include("${CMAKE_CURRENT_LIST_DIR}/Packs.cmake")

# The engine library always defines Engine::Internal::MountEngineShaderPack: the generated
# pack when embedding, else this no-op (also what SwimTests compiles).
set(SWIM_ENGINE_SHADER_PACK_STUB "${SWIM_ENGINE_BINARY_DIR}/Generated/Engine/EngineShaderPackStub.cpp"
	CACHE INTERNAL "No-op engine shader pack mount")
file(MAKE_DIRECTORY "${SWIM_ENGINE_BINARY_DIR}/Generated/Engine")
file(CONFIGURE OUTPUT "${SWIM_ENGINE_SHADER_PACK_STUB}"
	CONTENT "// Generated: this build does not embed the runtime shaders.
namespace Engine::Internal
{
	void MountEngineShaderPack() {}
}
")

# Whether a staged runtime shader file belongs in packs for the chosen backends.
function(swim_shader_pack_wants file result)
	set(backend "")
	if(file MATCHES "\\.spv$")
		set(backend spirv)
	elseif(file MATCHES "\\.dxil(\\.reflection\\.json)?$")
		set(backend dxil)
	elseif(file MATCHES "\\.metallib(\\.reflection\\.json)?$")
		set(backend metal)
	endif()
	if(backend STREQUAL "" OR backend IN_LIST SWIM_SHADER_PACK_BACKENDS)
		set(${result} TRUE PARENT_SCOPE)
	else()
		set(${result} FALSE PARENT_SCOPE)
	endif()
endfunction()

# Defines SwimRuntimeShaders (the staged set) once.
function(swim_define_runtime_shader_set)
	if(TARGET SwimRuntimeShaders)
		return()
	endif()
	get_property(SWIM_RUNTIME_SHADER_PROGRAMS GLOBAL PROPERTY SWIM_RUNTIME_SHADER_PROGRAMS)
	get_property(SWIM_REQUIRED_RUNTIME_SHADERS GLOBAL PROPERTY SWIM_REQUIRED_RUNTIME_SHADERS)
	list(LENGTH SWIM_RUNTIME_SHADER_PROGRAMS SWIM_PROGRAM_COUNT)
	list(LENGTH SWIM_REQUIRED_RUNTIME_SHADERS SWIM_REQUIRED_COUNT)
	set(SWIM_CATALOG "#pragma once\n#include <array>\n#include <string_view>\nnamespace Engine::Internal {\n")
	string(APPEND SWIM_CATALOG "inline constexpr std::array<std::string_view, ${SWIM_PROGRAM_COUNT}> RuntimeProgramNames{\n")
	foreach(SWIM_ENTRY IN LISTS SWIM_RUNTIME_SHADER_PROGRAMS)
		string(REPLACE "=" ";" SWIM_PAIR "${SWIM_ENTRY}")
		list(GET SWIM_PAIR 0 SWIM_RUNTIME_NAME)
		string(APPEND SWIM_CATALOG "\t\"${SWIM_RUNTIME_NAME}\",\n")
	endforeach()
	string(APPEND SWIM_CATALOG "};\ninline constexpr std::array<std::string_view, ${SWIM_REQUIRED_COUNT}> RequiredProgramNames{\n")
	foreach(SWIM_RUNTIME_NAME IN LISTS SWIM_REQUIRED_RUNTIME_SHADERS)
		string(APPEND SWIM_CATALOG "\t\"${SWIM_RUNTIME_NAME}\",\n")
	endforeach()
	string(APPEND SWIM_CATALOG "};\n}\n")
	file(MAKE_DIRECTORY "${SWIM_ENGINE_BINARY_DIR}/Generated/Engine")
	file(CONFIGURE OUTPUT "${SWIM_ENGINE_BINARY_DIR}/Generated/Engine/RuntimeShaderCatalog.h" CONTENT "${SWIM_CATALOG}" @ONLY)

	if(SWIM_OFFLINE_DEPENDENCY_STUBS)
		return()
	endif()
	if(NOT DEFINED SwimForwardOpaque_SPIRV)
		message(FATAL_ERROR
			"The runtime shader set needs the Slang programs defined with SWIM_ENABLE_VULKAN_RHI and SWIM_BUILD_SHADER_COMPILER."
		)
	endif()

	set(SWIM_RUNTIME_SHADER_ROOT "${SWIM_ENGINE_BINARY_DIR}/Generated/Shaders/RuntimeSet")
	set(SWIM_RUNTIME_SHADER_OUTPUTS "")
	set(SWIM_RUNTIME_SHADER_SOURCES "")
	foreach(SWIM_ENTRY IN LISTS SWIM_RUNTIME_SHADER_PROGRAMS)
		string(REPLACE "=" ";" SWIM_PAIR "${SWIM_ENTRY}")
		list(GET SWIM_PAIR 0 SWIM_RUNTIME_NAME)
		list(GET SWIM_PAIR 1 SWIM_PROGRAM)
		if(NOT DEFINED ${SWIM_PROGRAM}_SPIRV OR NOT DEFINED ${SWIM_PROGRAM}_REFLECTION)
			message(FATAL_ERROR "Runtime shader ${SWIM_RUNTIME_NAME}: program ${SWIM_PROGRAM} is not defined")
		endif()
		set(SWIM_STAGED
			"${SWIM_RUNTIME_SHADER_ROOT}/${SWIM_RUNTIME_NAME}.spv"
			"${SWIM_RUNTIME_SHADER_ROOT}/${SWIM_RUNTIME_NAME}.reflection.json")
		set(SWIM_STAGED_SOURCES "${${SWIM_PROGRAM}_SPIRV}" "${${SWIM_PROGRAM}_REFLECTION}")
		# DXIL beside SPIR-V when the Direct3D 12 backend is built (<Name>.dxil + reflection).
		if(DEFINED ${SWIM_PROGRAM}_DXIL)
			list(APPEND SWIM_STAGED
				"${SWIM_RUNTIME_SHADER_ROOT}/${SWIM_RUNTIME_NAME}.dxil"
				"${SWIM_RUNTIME_SHADER_ROOT}/${SWIM_RUNTIME_NAME}.dxil.reflection.json")
			list(APPEND SWIM_STAGED_SOURCES "${${SWIM_PROGRAM}_DXIL}" "${${SWIM_PROGRAM}_DXIL_REFLECTION}")
		endif()
		set(SWIM_COPIES "")
		foreach(SWIM_SOURCE SWIM_DESTINATION IN ZIP_LISTS SWIM_STAGED_SOURCES SWIM_STAGED)
			list(APPEND SWIM_COPIES COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SWIM_SOURCE}" "${SWIM_DESTINATION}")
		endforeach()
		add_custom_command(
			OUTPUT ${SWIM_STAGED}
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${SWIM_RUNTIME_SHADER_ROOT}"
			${SWIM_COPIES}
			DEPENDS ${SWIM_STAGED_SOURCES}
			COMMENT "Staging runtime shader ${SWIM_RUNTIME_NAME}"
			VERBATIM
		)
		list(APPEND SWIM_RUNTIME_SHADER_OUTPUTS ${SWIM_STAGED})
	endforeach()

	add_custom_target(SwimRuntimeShaders DEPENDS ${SWIM_RUNTIME_SHADER_OUTPUTS})
	swim_set_solution_folder(SwimRuntimeShaders "${SWIM_SOLUTION_FOLDER_TOOLS}")
	set(SWIM_RUNTIME_SHADER_DIR "${SWIM_RUNTIME_SHADER_ROOT}" CACHE INTERNAL "Staged runtime shader set" FORCE)

	if(SWIM_EMBED_RUNTIME_SHADERS)
		set(pack_files "")
		foreach(staged IN LISTS SWIM_RUNTIME_SHADER_OUTPUTS)
			swim_shader_pack_wants("${staged}" wanted)
			if(wanted)
				get_filename_component(file_name "${staged}" NAME)
				list(APPEND pack_files "Shaders/Runtime/${file_name}=${staged}")
			endif()
		endforeach()
		swim_add_pack(SwimEngineShaders
			EMBED SwimEngineRuntime
			FUNCTION Engine::Internal::MountEngineShaderPack
			FILES ${pack_files}
			DEPENDS SwimRuntimeShaders
		)
	else()
		target_sources(SwimEngineRuntime PRIVATE "${SWIM_ENGINE_SHADER_PACK_STUB}")
	endif()
endfunction()

# A host's own runtime shaders (swim_add_runtime_shader after the engine), packed into its
# executable when the engine embeds its set. Deferred to the end of the configure step so
# programs declared after swim_configure_shaders are included.
function(swim_embed_host_runtime_shaders target)
	get_property(files GLOBAL PROPERTY SWIM_LATE_RUNTIME_SHADER_FILES)
	set(pack_files "")
	foreach(entry IN LISTS files)
		swim_shader_pack_wants("${entry}" wanted)
		if(wanted)
			list(APPEND pack_files "${entry}")
		endif()
	endforeach()
	if(pack_files)
		swim_add_pack(${target}HostShaders EMBED ${target} FILES ${pack_files} DEPENDS SwimRuntimeShaders)
	endif()
endfunction()

function(swim_configure_shaders target)
	swim_define_runtime_shader_set()
	if(SWIM_OFFLINE_DEPENDENCY_STUBS)
		return()
	endif()

	if(NOT TARGET SwimRuntimeShaders)
		message(FATAL_ERROR
			"First-party shaders require the pinned Slang compiler. Enable SWIM_BUILD_SHADER_COMPILER."
		)
	endif()

	add_dependencies(${target} SwimRuntimeShaders)

	if(SWIM_EMBED_RUNTIME_SHADERS)
		# DEFER expands its arguments when the call runs, so bake the target name in now.
		cmake_language(EVAL CODE
			"cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL swim_embed_host_runtime_shaders [[${target}]])")
		return()
	endif()

	add_custom_command(TARGET ${target} POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_directory
			"${SWIM_RUNTIME_SHADER_DIR}"
			"$<TARGET_FILE_DIR:${target}>/Shaders/Runtime"
		VERBATIM
	)
	# The POST_BUILD copy runs only when the target relinks; a shader-only change must still
	# reach the deployed set, so this target copies on every build of ${target}.
	add_custom_target(${target}DeployShaders
		COMMAND "${CMAKE_COMMAND}" -E copy_directory
			"${SWIM_RUNTIME_SHADER_DIR}"
			"$<TARGET_FILE_DIR:${target}>/Shaders/Runtime"
		DEPENDS SwimRuntimeShaders
		VERBATIM
	)
	add_dependencies(${target}DeployShaders SwimRuntimeShaders)
	add_dependencies(${target} ${target}DeployShaders)
endfunction()
