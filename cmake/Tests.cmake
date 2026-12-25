# Swim Engine test build rules.
#
# The whole runnable test corpus is one program, `SwimTests`. Suites live under
# `Source/Tests/Suites/<group>` and register themselves through static
# initializers, so adding coverage never means adding a CMake target: drop a
# `.cpp` into the group directory whose dependencies it needs and the next
# configure picks it up.
#
# Header-boundary gates stay separate on purpose. Their whole value is that each
# one links only its own module, proving that module's public headers do not
# require anything else. Folding them into `SwimTests` (which links everything)
# would silently destroy that guarantee.

# Compiles one public-header/architecture gate as an object library.
#
#   swim_add_header_boundary(<name>
#     SOURCE <path>
#     [LINK <targets>...]
#     [INCLUDE <dirs>...]
#     [BUILD_BY_DEFAULT])
function(swim_add_header_boundary TARGET_NAME)
	cmake_parse_arguments(SWIM_BOUNDARY "BUILD_BY_DEFAULT" "SOURCE" "LINK;INCLUDE" ${ARGN})

	if(NOT SWIM_BOUNDARY_SOURCE)
		message(FATAL_ERROR "swim_add_header_boundary(${TARGET_NAME}) requires SOURCE")
	endif()

	if(SWIM_BOUNDARY_BUILD_BY_DEFAULT)
		add_library(${TARGET_NAME} OBJECT ${SWIM_BOUNDARY_SOURCE})
	else()
		add_library(${TARGET_NAME} OBJECT EXCLUDE_FROM_ALL ${SWIM_BOUNDARY_SOURCE})
	endif()

	target_include_directories(${TARGET_NAME} PRIVATE
		${PROJECT_SOURCE_DIR}/Source
		${SWIM_BOUNDARY_INCLUDE}
	)
	target_compile_features(${TARGET_NAME} PRIVATE cxx_std_20)

	if(SWIM_BOUNDARY_LINK)
		target_link_libraries(${TARGET_NAME} PRIVATE ${SWIM_BOUNDARY_LINK})
	endif()

	if(MSVC)
		target_compile_options(${TARGET_NAME} PRIVATE /utf-8 /W3 /permissive-)
	endif()

	source_group(TREE ${PROJECT_SOURCE_DIR} FILES ${SWIM_BOUNDARY_SOURCE})
	swim_set_solution_folder(${TARGET_NAME} "${SWIM_SOLUTION_FOLDER_TESTS}/Header Boundary")
endfunction()

# Collects every suite source under the given `Source/Tests/Suites` directories.
function(swim_collect_test_suite_sources OUT_VARIABLE)
	set(COLLECTED "")
	foreach(SUITE_DIRECTORY ${ARGN})
		file(GLOB_RECURSE GROUP_SOURCES
			${PROJECT_SOURCE_DIR}/Source/Tests/Suites/${SUITE_DIRECTORY}/*.cpp
			${PROJECT_SOURCE_DIR}/Source/Tests/Suites/${SUITE_DIRECTORY}/*.h
		)
		list(APPEND COLLECTED ${GROUP_SOURCES})
	endforeach()
	set(${OUT_VARIABLE} ${COLLECTED} PARENT_SCOPE)
endfunction()

# Defines the single `SwimTests` program plus the header-boundary gates.
#
# Call this once, from whichever point in the configure has the widest set of
# available dependency targets. Suite groups whose dependencies are absent in the
# current configuration are simply not compiled, so a Linux foundation build gets
# the foundation suites while a full Windows build gets everything.
function(swim_configure_tests)
	if(TARGET SwimTests)
		return()
	endif()

	# The suites cover every optional engine module (CMakeLists.txt SWIM_WITH_*).
	foreach(module SWIM_WITH_REPLAY_EDITOR SWIM_WITH_VIDEO_EXPORT SWIM_WITH_SHADER_LAB SWIM_WITH_TOOL_TRANSPORT)
		if(NOT ${module})
			message(STATUS "SwimTests is not built: it needs ${module}")
			return()
		endif()
	endforeach()

	# --- Header-boundary gates ---------------------------------------------

	swim_add_header_boundary(SwimPlatformPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/PlatformPublicHeaders.cpp)

	swim_add_header_boundary(SwimIoPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/IoPublicHeaders.cpp)

	swim_add_header_boundary(SwimAssetPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/AssetsPublicHeaders.cpp)

	swim_add_header_boundary(SwimAssetCompilerPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/AssetCompilerPublicHeaders.cpp)

	swim_add_header_boundary(SwimShaderCompilerPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/ShaderCompilerPublicHeaders.cpp)

	# Swim::Rhi and Swim::RhiVulkan no longer exist as targets (their sources
	# compile directly into whichever real binary needs them -- see
	# CMakeLists.txt's "Engine module source discovery"). Neither gate needs a
	# LINK any more: both public headers only ever needed the default
	# ${PROJECT_SOURCE_DIR}/Source include dir that swim_add_header_boundary()
	# already sets, and an OBJECT library like this one never actually links,
	# so RhiVulkanPublicHeaders.cpp taking the address of
	# Swim::RhiVulkan::CreateGraphicsSystem only needs the declaration.
	swim_add_header_boundary(SwimRhiPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/RhiPublicHeaders.cpp)
	swim_add_header_boundary(SwimRenderGraphPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/RenderGraphPublicHeaders.cpp
		BUILD_BY_DEFAULT)
	swim_add_header_boundary(SwimRenderResourcesPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/RenderResourcesPublicHeaders.cpp
		BUILD_BY_DEFAULT)
	# The CPU animation runtime (item 78) needs only the standard library and the
	# plain skeleton/clip asset structs.
	swim_add_header_boundary(SwimAnimationPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/AnimationPublicHeaders.cpp
		BUILD_BY_DEFAULT)

	swim_add_header_boundary(SwimTextUiPublicHeaders
		SOURCE Source/Tests/HeaderBoundary/TextUiPublicHeaders.cpp
		BUILD_BY_DEFAULT)

	if(SWIM_VULKAN_RHI_AVAILABLE)
		swim_add_header_boundary(SwimRhiVulkanPublicHeaders
			SOURCE Source/Tests/HeaderBoundary/RhiVulkanPublicHeaders.cpp
			BUILD_BY_DEFAULT)
	endif()

	if(NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
		# Swim::Physics is also gone; its one real dependency was PUBLIC
		# glm::glm (the generic physics headers use glm types directly), so
		# that is what these gates link now instead of the module target.
		swim_add_header_boundary(SwimPhysicsPublicHeaders
			SOURCE Source/Tests/HeaderBoundary/PhysicsPublicHeaders.cpp
			LINK glm::glm)

		# The backend contract gate builds by default: it is the cheapest possible
		# guard against a physics backend leaking back into generic test code.
		swim_add_header_boundary(SwimPhysicsBackendContractCompile
			SOURCE Source/Tests/HeaderBoundary/PhysicsBackendContractCompile.cpp
			LINK glm::glm
			BUILD_BY_DEFAULT)
		target_sources(SwimPhysicsBackendContractCompile PRIVATE Source/Tests/Framework/Test.cpp)
	endif()

	# --- The single test program -------------------------------------------

	set(SWIM_TEST_FRAMEWORK_SOURCES
		${PROJECT_SOURCE_DIR}/Source/Tests/Framework/Test.h
		${PROJECT_SOURCE_DIR}/Source/Tests/Framework/Test.cpp
		${PROJECT_SOURCE_DIR}/Source/Tests/Framework/TestRunner.h
		${PROJECT_SOURCE_DIR}/Source/Tests/Framework/TestRunner.cpp
		${PROJECT_SOURCE_DIR}/Source/Tests/Framework/TestMain.cpp
	)

	# Foundation suites that remain fully buildable even when dependency stubs are
	# active. Offline mode deliberately has no SDL headers, so Platform/Input/IO
	# suites join the same single SwimTests program only in dependency-enabled builds.
	swim_collect_test_suite_sources(SWIM_TEST_SUITE_SOURCES
		Core
		Memory
		Jobs
		Assets
		Physics/Generic
		Scene/Headless
		RHI
		RenderGraph
		RenderResources
		RenderGeometry
		RenderScene
		RenderVisibility
		RenderMaterials
		RenderGpuMaterials
		RenderEnvironment
		RenderLights
		RenderClusteredLighting
		RenderForwardPlus
		RenderShadows
		RenderPostProcess
		RenderTemporal
		RenderScreenSpace
		RenderParticles
		RenderSkinning
		Animation
		Replay
		Commands
	)

	set(SWIM_TEST_FIXTURE_SOURCES "")
	set(SWIM_TEST_LINK_LIBRARIES "")

	# SwimCore/Commands/Memory/Jobs/Assets/Rhi are no longer separate targets
	# (see CMakeLists.txt's "Engine module source discovery"), so SwimTests
	# compiles their sources directly instead of linking module libraries.
	# SWIM_TEST_MODULE_SOURCES is a straight union of disjoint source lists,
	# never a target -- the one place duplication could happen is Assets,
	# which SwimAssetCompiler also embeds: when that target exists, SwimTests
	# gets Assets through linking it instead of compiling Assets a second time
	# into the same binary.
	set(SWIM_TEST_MODULE_SOURCES
		${SWIM_RENDER_GRAPH_SOURCES}
		${SWIM_ANIMATION_SOURCES}
		${SWIM_REPLAY_SOURCES}
		${SWIM_CORE_SOURCES}
		${SWIM_COMMANDS_SOURCES}
		${SWIM_MEMORY_SOURCES}
		${SWIM_JOB_SOURCES}
	)
	list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::Mimalloc Swim::EnkiTS)

	if(NOT TARGET SwimAssetCompiler)
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_ASSET_SOURCES})
	endif()

	if(NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
		swim_collect_test_suite_sources(SWIM_PLATFORM_FOUNDATION_SUITES
			IO
			Input
			RenderResidency
		)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_PLATFORM_FOUNDATION_SUITES})
		list(APPEND SWIM_TEST_MODULE_SOURCES
			${SWIM_IO_SOURCES}
			${SWIM_RENDER_RESIDENCY_SOURCES}
			${SWIM_PLATFORM_SOURCES}
			${SWIM_INPUT_SOURCES}
			${SWIM_PHYSICS_SOURCES}
		)
		list(APPEND SWIM_TEST_LINK_LIBRARIES ${SWIM_SDL3_TARGET} glm::glm)
	endif()

	find_package(Threads REQUIRED)
	list(APPEND SWIM_TEST_LINK_LIBRARIES Threads::Threads)

	if(TARGET SwimAssetCompiler)
		swim_collect_test_suite_sources(SWIM_ASSET_COMPILER_SUITES AssetCompiler)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_ASSET_COMPILER_SUITES})
		list(APPEND SWIM_TEST_FIXTURE_SOURCES ${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/DracoTriangleFixture.h)
		list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::AssetCompiler Swim::AssetCompilerDraco)
	endif()

	# Text/UI suites cover shaping, atlas residency, retained layout and input; the libraries
	# are private to SwimTests like every other module dependency.
	if(SWIM_TEXT_DEPENDENCIES_AVAILABLE)
		swim_collect_test_suite_sources(SWIM_TEXT_SUITES Text UI RenderUi)
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_TEXT_UI_SOURCES} ${SWIM_RENDER_UI_SOURCES})
		if(NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
			# The Input -> UiDocument bridge needs the Input foundation sources, which
			# only dependency-enabled builds compile into SwimTests.
			swim_collect_test_suite_sources(SWIM_UI_INPUT_SUITES UiInput)
			list(APPEND SWIM_TEXT_SUITES ${SWIM_UI_INPUT_SUITES})
			list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_UI_INPUT_SOURCES})
		endif()
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_TEXT_SUITES})
		list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::TextDependencies)
	endif()

	if(TARGET SwimShaderCompiler)
		swim_collect_test_suite_sources(SWIM_SHADER_COMPILER_SUITES ShaderCompiler)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_SHADER_COMPILER_SUITES})
		list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::ShaderCompiler)
	endif()

	# Scene/ECS suites consume EnTT, which exists once the runtime dependency surface
	# (cmake/Dependencies.cmake) is configured.
	if(TARGET EnTT::EnTT)
		swim_collect_test_suite_sources(SWIM_SCENE_ECS_SUITES Scene/Ecs)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_SCENE_ECS_SUITES})
		# RenderExtractor (EnTT -> GPU Scene) is compiled with the Scene/ECS suites.
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_SCENE_RENDER_EXTRACTION_SOURCES})
		list(APPEND SWIM_TEST_LINK_LIBRARIES EnTT::EnTT glm::glm)
	endif()

	# The engine runtime (Phase 22/23: state machine, simulation clock, scenes, tags,
	# behaviours, camera, the frame renderer and its scene bridge, the UI runtime) and
	# the windowless part of the editor compile into SwimTests, so their suites (Engine,
	# Editor) run headless. A game's tests are its project's.
	if(SWIM_BUILD_ENGINE AND DEFINED SWIM_ENGINE_SOURCES AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
		swim_collect_test_suite_sources(SWIM_ENGINE_RUNTIME_SUITES Engine Editor)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_ENGINE_RUNTIME_SUITES})
		# The library of the programs with which projects bake their assets (swim_add_game_baker).
		if(TARGET SwimAssetCompiler)
			swim_collect_test_suite_sources(SWIM_ASSET_BAKER_SUITES AssetBaker)
			list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_ASSET_BAKER_SUITES})
			list(APPEND SWIM_TEST_MODULE_SOURCES ${PROJECT_SOURCE_DIR}/Source/Tools/AssetBaker/AssetBaker.cpp ${PROJECT_SOURCE_DIR}/Source/Tools/AssetBaker/AssetRecipe.cpp)
		endif()
		# The part of the editor that needs no window: transactions, saving, recovery.
		file(GLOB SWIM_EDITOR_CORE_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/Source/Editor/Core/*.cpp ${PROJECT_SOURCE_DIR}/Source/Editor/App/ClipEdit.cpp ${PROJECT_SOURCE_DIR}/Source/Host/ModuleCheck.cpp)
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_ENGINE_SOURCES} ${SWIM_EDITOR_CORE_SOURCES}
			"${SWIM_ENGINE_BINARY_DIR}/Generated/Engine/EngineShaderPackStub.cpp")
		list(APPEND SWIM_TEST_LINK_LIBRARIES EnTT::EnTT spdlog::spdlog glm::glm)
		if(WIN32)
			list(APPEND SWIM_TEST_LINK_LIBRARIES ws2_32) # Tooling/Runtime loopback transport.
		endif()
		if(TARGET SwimShaderCompiler)
			list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::ShaderCompiler)
		endif()
		# Audio file decoding (replay music) without the playback backend: tests open no device.
		if(SWIM_AUDIO_AVAILABLE)
			list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::Miniaudio)
			set(SWIM_TEST_DECODES_AUDIO TRUE)
		endif()
		set(SWIM_TEST_COMPILES_ENGINE TRUE)
	endif()

	if(SWIM_VULKAN_RHI_AVAILABLE)
		swim_collect_test_suite_sources(SWIM_VULKAN_RHI_SUITES RHIVulkan)
		list(APPEND SWIM_TEST_FIXTURE_SOURCES
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanCommandCapture.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanPipelineCapture.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanDescriptorCapture.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanComputeCapture.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanStorageTextureCapture.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/SampledDimensionData.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanSmokeDiagnostics.h
			${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/VulkanValidationCapture.h
		)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_VULKAN_RHI_SUITES})
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_VULKAN_RHI_SOURCES})
		# Backend dispatch-spy suites inspect native commands without a GPU.
		# These dependencies remain private to the test executable.
		list(APPEND SWIM_TEST_LINK_LIBRARIES ${SWIM_VULKAN_RHI_PRIVATE_LIBS})
	endif()

	if(SWIM_D3D12_RHI_AVAILABLE)
		swim_collect_test_suite_sources(SWIM_D3D12_RHI_SUITES RHID3D12)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_D3D12_RHI_SUITES})
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_D3D12_RHI_SOURCES})
		list(APPEND SWIM_TEST_LINK_LIBRARIES ${SWIM_D3D12_RHI_PRIVATE_LIBS})
	endif()

	if(SWIM_PHYSX_BACKEND_AVAILABLE)
		swim_collect_test_suite_sources(SWIM_PHYSX_SUITES Physics/PhysX)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_PHYSX_SUITES})
		list(APPEND SWIM_TEST_FIXTURE_SOURCES ${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/PhysicsBackendContract.h)
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_PHYSX_BACKEND_SOURCES})
		list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::PhysX)
		if(TARGET SwimPhysXBuild)
			list(APPEND SWIM_TEST_EXTRA_DEPENDENCIES SwimPhysXBuild)
		endif()
	endif()

	if(SWIM_JOLT_BACKEND_AVAILABLE)
		swim_collect_test_suite_sources(SWIM_JOLT_SUITES Physics/Jolt)
		list(APPEND SWIM_TEST_SUITE_SOURCES ${SWIM_JOLT_SUITES})
		list(APPEND SWIM_TEST_FIXTURE_SOURCES ${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/PhysicsBackendContract.h)
		list(APPEND SWIM_TEST_MODULE_SOURCES ${SWIM_JOLT_BACKEND_SOURCES})
		list(APPEND SWIM_TEST_LINK_LIBRARIES Swim::Jolt)
	endif()

	list(REMOVE_DUPLICATES SWIM_TEST_FIXTURE_SOURCES)
	# The engine list overlaps the per-module lists above; compile each file once.
	list(REMOVE_DUPLICATES SWIM_TEST_MODULE_SOURCES)
	list(REMOVE_DUPLICATES SWIM_TEST_LINK_LIBRARIES)

	add_executable(SwimTests EXCLUDE_FROM_ALL
		${SWIM_TEST_FRAMEWORK_SOURCES}
		${SWIM_TEST_FIXTURE_SOURCES}
		${SWIM_TEST_SUITE_SOURCES}
		${SWIM_TEST_MODULE_SOURCES}
	)
	add_executable(Swim::Tests ALIAS SwimTests)

	if(SWIM_TEST_EXTRA_DEPENDENCIES)
		add_dependencies(SwimTests ${SWIM_TEST_EXTRA_DEPENDENCIES})
	endif()

	# Fixtures are header-only; keep them visible in the IDE without compiling.
	if(SWIM_TEST_FIXTURE_SOURCES)
		set_source_files_properties(${SWIM_TEST_FIXTURE_SOURCES} PROPERTIES HEADER_FILE_ONLY TRUE)
	endif()

	target_include_directories(SwimTests PRIVATE ${PROJECT_BINARY_DIR}/Generated ${PROJECT_SOURCE_DIR}/Source)
	if(SWIM_TEXT_DEPENDENCIES_AVAILABLE)
		target_compile_definitions(SwimTests PRIVATE
			SWIM_TEXT_FONT_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/Fonts/SwimTextFixture.ttf"
			SWIM_TEXT_FALLBACK_FONT_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/Source/Tests/Fixtures/Fonts/SwimTextFallbackFixture.ttf")
	endif()
	target_compile_features(SwimTests PRIVATE cxx_std_20)
	target_link_libraries(SwimTests PRIVATE ${SWIM_TEST_LINK_LIBRARIES})

	# Compile definitions that used to be PRIVATE to a module's own retired
	# target now apply directly to SwimTests, since those modules' sources
	# compile as part of it.
	target_compile_definitions(SwimTests PRIVATE
		$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
		$<$<PLATFORM_ID:Windows>:NOMINMAX>
		SWIM_MEMORY_USE_MIMALLOC=$<BOOL:${SWIM_MEMORY_USE_MIMALLOC}>
		SWIM_JOBS_USE_ENKITS=$<BOOL:${SWIM_JOBS_USE_ENKITS}>
	)
	if(SWIM_TEST_COMPILES_ENGINE)
		target_compile_definitions(SwimTests PRIVATE
			SWIM_TESTS_HAVE_ENGINE=1
			SWIM_ENABLE_DEV_ASSET_AUTOCOOK=0
			SWIM_ENABLE_PHYSX_BACKEND=$<BOOL:${SWIM_PHYSX_BACKEND_AVAILABLE}>
			SWIM_ENABLE_JOLT_BACKEND=$<BOOL:${SWIM_JOLT_BACKEND_AVAILABLE}>
			SWIM_TEST_ASSET_ROOT="${PROJECT_SOURCE_DIR}/Assets"
			# The engine sources compiled in read the repository's Assets/ (fonts, scenes), like a
			# development engine build: no copied Assets/ folder next to the test binary.
			SWIM_DEVELOPMENT_ASSET_ROOT="${PROJECT_SOURCE_DIR}/Assets"
			$<$<CONFIG:Debug>:_SWIM_DEBUG>
			SWIM_WITH_NVAPI=$<BOOL:${SWIM_NVAPI_AVAILABLE}>
		)
		if(SWIM_NVAPI_AVAILABLE)
			target_link_libraries(SwimTests PRIVATE SwimNvapi)
		endif()
		if(SWIM_TEST_DECODES_AUDIO)
			target_compile_definitions(SwimTests PRIVATE SWIM_AUDIO_DECODE_MINIAUDIO=1)
		endif()
		# Video export encoders, as the runtime gets them (CMakeLists.txt).
		if(SWIM_MEDIA_FOUNDATION_AVAILABLE)
			target_link_libraries(SwimTests PRIVATE mfplat mfreadwrite mfuuid d3d11)
			target_compile_definitions(SwimTests PRIVATE SWIM_VIDEO_MEDIA_FOUNDATION=1)
		endif()
		if(SWIM_FFMPEG_AVAILABLE)
			target_link_libraries(SwimTests PRIVATE Swim::FFmpeg)
			target_compile_definitions(SwimTests PRIVATE SWIM_VIDEO_FFMPEG=1)
		endif()
	endif()
	if(SWIM_VULKAN_RHI_AVAILABLE)
		target_compile_definitions(SwimTests PRIVATE ${SWIM_VULKAN_RHI_PRIVATE_DEFINITIONS})
	endif()
	if(SWIM_D3D12_RHI_AVAILABLE)
		target_compile_definitions(SwimTests PRIVATE ${SWIM_D3D12_RHI_PRIVATE_DEFINITIONS})
	endif()

	if(TARGET SwimRhiSmokeShaders)
		add_dependencies(SwimTests SwimRhiSmokeShaders)
		target_compile_definitions(SwimTests PRIVATE
			SWIM_RHI_TRIANGLE_SPIRV_PATH="${SwimRhiTriangle_SPIRV}"
			SWIM_RHI_TRIANGLE_REFLECTION_PATH="${SwimRhiTriangle_REFLECTION}"
			SWIM_RHI_PUSH_CONSTANTS_SPIRV_PATH="${SwimRhiPushConstants_SPIRV}"
			SWIM_RHI_PUSH_CONSTANTS_REFLECTION_PATH="${SwimRhiPushConstants_REFLECTION}"
			SWIM_RHI_COMPUTE_SPIRV_PATH="${SwimRhiCompute_SPIRV}"
			SWIM_RHI_COMPUTE_REFLECTION_PATH="${SwimRhiCompute_REFLECTION}"
			SWIM_RHI_NESTED_PARAMETERS_SPIRV_PATH="${SwimRhiNestedParameters_SPIRV}"
			SWIM_RHI_NESTED_PARAMETERS_REFLECTION_PATH="${SwimRhiNestedParameters_REFLECTION}"
			SWIM_RHI_NESTED_GRAPHICS_REFLECTION_PATH="${SwimRhiNestedGraphics_REFLECTION}"
			SWIM_RHI_DEPTH_SAMPLING_SPIRV_PATH="${SwimRhiDepthSampling_SPIRV}"
			SWIM_RHI_DEPTH_SAMPLING_REFLECTION_PATH="${SwimRhiDepthSampling_REFLECTION}"
			SWIM_RHI_SAMPLED_DIMENSIONS_SPIRV_PATH="${SwimRhiSampledDimensions_SPIRV}"
			SWIM_RHI_SAMPLED_DIMENSIONS_REFLECTION_PATH="${SwimRhiSampledDimensions_REFLECTION}"
			SWIM_RHI_SAMPLED_CUBE_ARRAY_SPIRV_PATH="${SwimRhiSampledCubeArray_SPIRV}"
			SWIM_RHI_SAMPLED_CUBE_ARRAY_REFLECTION_PATH="${SwimRhiSampledCubeArray_REFLECTION}"
			SWIM_RHI_SAMPLED_INTEGER_SPIRV_PATH="${SwimRhiSampledInteger_SPIRV}"
			SWIM_RHI_SAMPLED_INTEGER_REFLECTION_PATH="${SwimRhiSampledInteger_REFLECTION}"
			SWIM_RHI_DESCRIPTOR_ARRAYS_SPIRV_PATH="${SwimRhiDescriptorArrays_SPIRV}"
			SWIM_RHI_DESCRIPTOR_ARRAYS_REFLECTION_PATH="${SwimRhiDescriptorArrays_REFLECTION}"
			SWIM_RHI_SCOPED_COMPUTE_SPIRV_PATH="${SwimRhiScopedCompute_SPIRV}"
			SWIM_RHI_SCOPED_COMPUTE_REFLECTION_PATH="${SwimRhiScopedCompute_REFLECTION}"
			SWIM_RHI_SCOPED_GRAPHICS_REFLECTION_PATH="${SwimRhiScopedGraphics_REFLECTION}"
			SWIM_RHI_STORAGE_TEXTURE_SPIRV_PATH="${SwimRhiStorageTexture_SPIRV}"
			SWIM_RHI_STORAGE_TEXTURE_REFLECTION_PATH="${SwimRhiStorageTexture_REFLECTION}"
			SWIM_RHI_VERTEX_INPUT_SPIRV_PATH="${SwimRhiVertexInput_SPIRV}"
			SWIM_RHI_VERTEX_INPUT_REFLECTION_PATH="${SwimRhiVertexInput_REFLECTION}"
			SWIM_RHI_TEXTURE_SPIRV_PATH="${SwimRhiTexture_SPIRV}"
			SWIM_RHI_TEXTURE_REFLECTION_PATH="${SwimRhiTexture_REFLECTION}"
			SWIM_RHI_BINDLESS_SPIRV_PATH="${SwimRhiBindless_SPIRV}"
			SWIM_RHI_BINDLESS_REFLECTION_PATH="${SwimRhiBindless_REFLECTION}"
			SWIM_RHI_GPU_SCENE_PROBE_SPIRV_PATH="${SwimRhiGpuSceneProbe_SPIRV}"
			SWIM_RHI_GPU_SCENE_PROBE_REFLECTION_PATH="${SwimRhiGpuSceneProbe_REFLECTION}"
			SWIM_GPU_VISIBILITY_SPIRV_PATH="${SwimGpuVisibility_SPIRV}"
			SWIM_GPU_VISIBILITY_REFLECTION_PATH="${SwimGpuVisibility_REFLECTION}"
			SWIM_HZB_REDUCE_SPIRV_PATH="${SwimHzbReduce_SPIRV}"
			SWIM_HZB_REDUCE_REFLECTION_PATH="${SwimHzbReduce_REFLECTION}"
			SWIM_STANDARD_MATERIAL_REFLECTION_PATH="${SwimStandardMaterialProbe_REFLECTION}"
			SWIM_RHI_STANDARD_PBR_SPIRV_PATH="${SwimRhiStandardPbrProbe_SPIRV}"
			SWIM_RHI_STANDARD_PBR_REFLECTION_PATH="${SwimRhiStandardPbrProbe_REFLECTION}"
			SWIM_RHI_STANDARD_MATERIAL_DRAW_SPIRV_PATH="${SwimRhiStandardMaterialDraw_SPIRV}"
			SWIM_RHI_STANDARD_MATERIAL_DRAW_REFLECTION_PATH="${SwimRhiStandardMaterialDraw_REFLECTION}"
			SWIM_RHI_GPU_DRIVEN_DRAW_SPIRV_PATH="${SwimRhiGpuDrivenDraw_SPIRV}"
			SWIM_RHI_GPU_DRIVEN_DRAW_REFLECTION_PATH="${SwimRhiGpuDrivenDraw_REFLECTION}"
			SWIM_ENVIRONMENT_SKY_SPIRV_PATH="${SwimEnvironmentSky_SPIRV}"
			SWIM_ENVIRONMENT_SKY_REFLECTION_PATH="${SwimEnvironmentSky_REFLECTION}"
			SWIM_ENVIRONMENT_DOWNSAMPLE_SPIRV_PATH="${SwimEnvironmentDownsample_SPIRV}"
			SWIM_ENVIRONMENT_DOWNSAMPLE_REFLECTION_PATH="${SwimEnvironmentDownsample_REFLECTION}"
			SWIM_ENVIRONMENT_PREFILTER_SPIRV_PATH="${SwimEnvironmentPrefilter_SPIRV}"
			SWIM_ENVIRONMENT_PREFILTER_REFLECTION_PATH="${SwimEnvironmentPrefilter_REFLECTION}"
			SWIM_ENVIRONMENT_IRRADIANCE_SPIRV_PATH="${SwimEnvironmentIrradiance_SPIRV}"
			SWIM_ENVIRONMENT_IRRADIANCE_REFLECTION_PATH="${SwimEnvironmentIrradiance_REFLECTION}"
			SWIM_ENVIRONMENT_BRDF_LUT_SPIRV_PATH="${SwimEnvironmentBrdfLut_SPIRV}"
			SWIM_ENVIRONMENT_BRDF_LUT_REFLECTION_PATH="${SwimEnvironmentBrdfLut_REFLECTION}"
			SWIM_RHI_PBR_GALLERY_SPIRV_PATH="${SwimRhiPbrGallery_SPIRV}"
			SWIM_RHI_PBR_GALLERY_REFLECTION_PATH="${SwimRhiPbrGallery_REFLECTION}"
			SWIM_RHI_GPU_LIGHT_PROBE_SPIRV_PATH="${SwimRhiGpuLightProbe_SPIRV}"
			SWIM_RHI_GPU_LIGHT_PROBE_REFLECTION_PATH="${SwimRhiGpuLightProbe_REFLECTION}"
			SWIM_CLUSTER_LIGHT_CULL_SPIRV_PATH="${SwimClusterLightCull_SPIRV}"
			SWIM_CLUSTER_LIGHT_CULL_REFLECTION_PATH="${SwimClusterLightCull_REFLECTION}"
			SWIM_CLUSTER_BOUNDS_SPIRV_PATH="${SwimClusterBounds_SPIRV}"
			SWIM_CLUSTER_BOUNDS_REFLECTION_PATH="${SwimClusterBounds_REFLECTION}"
			SWIM_CLUSTER_ASSIGN_SPIRV_PATH="${SwimClusterAssign_SPIRV}"
			SWIM_CLUSTER_ASSIGN_REFLECTION_PATH="${SwimClusterAssign_REFLECTION}"
			SWIM_CLUSTER_SCAN_SPIRV_PATH="${SwimClusterScan_SPIRV}"
			SWIM_CLUSTER_SCAN_REFLECTION_PATH="${SwimClusterScan_REFLECTION}"
			SWIM_CLUSTER_HEATMAP_SPIRV_PATH="${SwimClusterHeatmap_SPIRV}"
			SWIM_CLUSTER_HEATMAP_REFLECTION_PATH="${SwimClusterHeatmap_REFLECTION}"
			SWIM_RHI_CLUSTERED_LIGHT_PROBE_SPIRV_PATH="${SwimRhiClusteredLightProbe_SPIRV}"
			SWIM_RHI_CLUSTERED_LIGHT_PROBE_REFLECTION_PATH="${SwimRhiClusteredLightProbe_REFLECTION}"
			SWIM_FORWARD_OPAQUE_SPIRV_PATH="${SwimForwardOpaque_SPIRV}"
			SWIM_FORWARD_OPAQUE_REFLECTION_PATH="${SwimForwardOpaque_REFLECTION}"
			SWIM_FORWARD_TRANSPARENT_SPIRV_PATH="${SwimForwardTransparent_SPIRV}"
			SWIM_FORWARD_TRANSPARENT_REFLECTION_PATH="${SwimForwardTransparent_REFLECTION}"
			SWIM_FORWARD_TRANSPARENT_SORT_SPIRV_PATH="${SwimForwardTransparentSort_SPIRV}"
			SWIM_FORWARD_TRANSPARENT_SORT_REFLECTION_PATH="${SwimForwardTransparentSort_REFLECTION}"
			SWIM_SHADOW_DEPTH_SPIRV_PATH="${SwimShadowDepth_SPIRV}"
			SWIM_SHADOW_DEPTH_REFLECTION_PATH="${SwimShadowDepth_REFLECTION}"
			SWIM_SHADOW_CLEAR_SPIRV_PATH="${SwimShadowClear_SPIRV}"
			SWIM_SHADOW_CLEAR_REFLECTION_PATH="${SwimShadowClear_REFLECTION}"
			SWIM_SHADOW_MASKED_SPIRV_PATH="${SwimShadowMasked_SPIRV}"
			SWIM_SHADOW_MASKED_REFLECTION_PATH="${SwimShadowMasked_REFLECTION}"
			SWIM_POST_HISTOGRAM_SPIRV_PATH="${SwimPostHistogram_SPIRV}"
			SWIM_POST_HISTOGRAM_REFLECTION_PATH="${SwimPostHistogram_REFLECTION}"
			SWIM_POST_EXPOSURE_SPIRV_PATH="${SwimPostExposure_SPIRV}"
			SWIM_POST_EXPOSURE_REFLECTION_PATH="${SwimPostExposure_REFLECTION}"
			SWIM_POST_BLOOM_DOWNSAMPLE_SPIRV_PATH="${SwimPostBloomDownsample_SPIRV}"
			SWIM_POST_BLOOM_DOWNSAMPLE_REFLECTION_PATH="${SwimPostBloomDownsample_REFLECTION}"
			SWIM_POST_BLOOM_UPSAMPLE_SPIRV_PATH="${SwimPostBloomUpsample_SPIRV}"
			SWIM_POST_BLOOM_UPSAMPLE_REFLECTION_PATH="${SwimPostBloomUpsample_REFLECTION}"
			SWIM_POST_COMPOSITE_SPIRV_PATH="${SwimPostComposite_SPIRV}"
			SWIM_POST_COMPOSITE_REFLECTION_PATH="${SwimPostComposite_REFLECTION}"
			SWIM_POST_COMPOSITE_HDR_SPIRV_PATH="${SwimPostCompositeHdr_SPIRV}"
			SWIM_POST_COMPOSITE_HDR_REFLECTION_PATH="${SwimPostCompositeHdr_REFLECTION}"
			SWIM_TEMPORAL_RESOLVE_SPIRV_PATH="${SwimTemporalResolve_SPIRV}"
			SWIM_TEMPORAL_RESOLVE_REFLECTION_PATH="${SwimTemporalResolve_REFLECTION}"
			SWIM_SCREEN_SPACE_AO_SPIRV_PATH="${SwimScreenSpaceAo_SPIRV}"
			SWIM_SCREEN_SPACE_AO_REFLECTION_PATH="${SwimScreenSpaceAo_REFLECTION}"
			SWIM_SCREEN_SPACE_BLUR_SPIRV_PATH="${SwimScreenSpaceBlur_SPIRV}"
			SWIM_SCREEN_SPACE_BLUR_REFLECTION_PATH="${SwimScreenSpaceBlur_REFLECTION}"
			SWIM_SCREEN_SPACE_COMPOSITE_SPIRV_PATH="${SwimScreenSpaceComposite_SPIRV}"
			SWIM_SCREEN_SPACE_COMPOSITE_REFLECTION_PATH="${SwimScreenSpaceComposite_REFLECTION}"
			SWIM_SCREEN_SPACE_REFLECTION_SPIRV_PATH="${SwimScreenSpaceReflection_SPIRV}"
			SWIM_SCREEN_SPACE_REFLECTION_REFLECTION_PATH="${SwimScreenSpaceReflection_REFLECTION}"
			SWIM_PARTICLE_SIMULATE_SPIRV_PATH="${SwimParticleSimulate_SPIRV}"
			SWIM_PARTICLE_SIMULATE_REFLECTION_PATH="${SwimParticleSimulate_REFLECTION}"
			SWIM_PARTICLE_EMIT_SPIRV_PATH="${SwimParticleEmit_SPIRV}"
			SWIM_PARTICLE_EMIT_REFLECTION_PATH="${SwimParticleEmit_REFLECTION}"
			SWIM_PARTICLE_COMPACT_SPIRV_PATH="${SwimParticleCompact_SPIRV}"
			SWIM_PARTICLE_COMPACT_REFLECTION_PATH="${SwimParticleCompact_REFLECTION}"
			SWIM_PARTICLE_FINALIZE_SPIRV_PATH="${SwimParticleFinalize_SPIRV}"
			SWIM_PARTICLE_FINALIZE_REFLECTION_PATH="${SwimParticleFinalize_REFLECTION}"
			SWIM_PARTICLE_RENDER_SPIRV_PATH="${SwimParticleRender_SPIRV}"
			SWIM_PARTICLE_RENDER_REFLECTION_PATH="${SwimParticleRender_REFLECTION}"
			SWIM_SKINNING_SPIRV_PATH="${SwimSkinning_SPIRV}"
			SWIM_SKINNING_REFLECTION_PATH="${SwimSkinning_REFLECTION}"
			SWIM_UI_QUAD_SPIRV_PATH="${SwimUiQuad_SPIRV}"
			SWIM_UI_QUAD_REFLECTION_PATH="${SwimUiQuad_REFLECTION}"
		)
	endif()

	# DXIL of every Slang program: the D3D12 smokes run each Vulkan smoke's programs.
	if(TARGET SwimRhiSmokeShaders AND SWIM_D3D12_RHI_AVAILABLE AND DEFINED SwimRhiCompute_DXIL)
		get_property(SWIM_TEST_DXIL_OUTPUTS GLOBAL PROPERTY SWIM_SLANG_DXIL_OUTPUTS)
		add_custom_target(SwimRhiSmokeDxil DEPENDS ${SWIM_TEST_DXIL_OUTPUTS})
		swim_set_solution_folder(SwimRhiSmokeDxil "${SWIM_SOLUTION_FOLDER_TESTS}")
		add_dependencies(SwimTests SwimRhiSmokeDxil)
		target_compile_definitions(SwimTests PRIVATE
			SWIM_RHI_TRIANGLE_DXIL_PATH="${SwimRhiTriangle_DXIL}"
			SWIM_RHI_TRIANGLE_DXIL_REFLECTION_PATH="${SwimRhiTriangle_DXIL_REFLECTION}"
			SWIM_RHI_PUSH_CONSTANTS_DXIL_PATH="${SwimRhiPushConstants_DXIL}"
			SWIM_RHI_PUSH_CONSTANTS_DXIL_REFLECTION_PATH="${SwimRhiPushConstants_DXIL_REFLECTION}"
			SWIM_RHI_COMPUTE_DXIL_PATH="${SwimRhiCompute_DXIL}"
			SWIM_RHI_COMPUTE_DXIL_REFLECTION_PATH="${SwimRhiCompute_DXIL_REFLECTION}"
			SWIM_RHI_STORAGE_TEXTURE_DXIL_PATH="${SwimRhiStorageTexture_DXIL}"
			SWIM_RHI_STORAGE_TEXTURE_DXIL_REFLECTION_PATH="${SwimRhiStorageTexture_DXIL_REFLECTION}"
			SWIM_RHI_BINDLESS_DXIL_PATH="${SwimRhiBindless_DXIL}"
			SWIM_RHI_BINDLESS_DXIL_REFLECTION_PATH="${SwimRhiBindless_DXIL_REFLECTION}"
			SWIM_RHI_VERTEX_INPUT_DXIL_PATH="${SwimRhiVertexInput_DXIL}"
			SWIM_RHI_VERTEX_INPUT_DXIL_REFLECTION_PATH="${SwimRhiVertexInput_DXIL_REFLECTION}"
		)
	endif()

	# The runtime shader set (FrameRenderer smokes and the ShaderLibrary tests).
	if(TARGET SwimRuntimeShaders)
		add_dependencies(SwimTests SwimRuntimeShaders)
		target_compile_definitions(SwimTests PRIVATE SWIM_RUNTIME_SHADER_DIR="${SWIM_RUNTIME_SHADER_DIR}")
	endif()

	if(TARGET SwimSlangReflectionSample)
		add_dependencies(SwimTests SwimSlangReflectionSample)
		target_compile_definitions(SwimTests PRIVATE
			SWIM_SLANG_REFLECTION_SAMPLE_PATH="${SWIM_SLANG_REFLECTION_SAMPLE}"
			SWIM_SLANG_SPIRV_SAMPLE_PATH="${SWIM_SLANG_SPIRV_SAMPLE}"
		)
	endif()

	if(MSVC)
		# /Zc:preprocessor: MSVC's legacy (non-conforming) preprocessor can
		# mis-scan macro-argument boundaries around raw string literals that
		# contain literal '(' / ')' characters (e.g. a SWIM_CHECK(...) whose
		# argument is a raw string like R"(...)..."), silently truncating the
		# argument and leaking the rest of the literal as unrelated tokens.
		# The conforming preprocessor Microsoft ships behind this flag does
		# not have that gap; test code is exactly where raw strings-as-macro-
		# arguments come up, so this target opts in explicitly.
		target_compile_options(SwimTests PRIVATE /MP /utf-8 /W3 /permissive- /Zc:preprocessor /external:anglebrackets /external:W0)
		if(SWIM_WARNINGS_AS_ERRORS)
			target_compile_options(SwimTests PRIVATE /WX)
		endif()
	else()
		target_compile_options(SwimTests PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
		if(SWIM_WARNINGS_AS_ERRORS)
			target_compile_options(SwimTests PRIVATE -Werror)
		endif()
	endif()

	# Generated sources may live outside the source tree (a build folder elsewhere): grouped by tree only what is in it.
	set(SWIM_TEST_GROUPED_SOURCES "")
	foreach(source IN LISTS SWIM_TEST_FRAMEWORK_SOURCES SWIM_TEST_FIXTURE_SOURCES SWIM_TEST_SUITE_SOURCES SWIM_TEST_MODULE_SOURCES)
		string(FIND "${source}" "${PROJECT_SOURCE_DIR}/" at)
		if(at EQUAL 0)
			list(APPEND SWIM_TEST_GROUPED_SOURCES "${source}")
		endif()
	endforeach()
	source_group(TREE ${PROJECT_SOURCE_DIR} FILES ${SWIM_TEST_GROUPED_SOURCES})
	swim_set_solution_folder(SwimTests "${SWIM_SOLUTION_FOLDER_TESTS}")

	set_property(TARGET SwimTests PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})

	list(LENGTH SWIM_TEST_SUITE_SOURCES SWIM_TEST_SUITE_SOURCE_COUNT)
	message(STATUS "Swim tests: SwimTests compiles ${SWIM_TEST_SUITE_SOURCE_COUNT} suite source file(s)")
endfunction()
