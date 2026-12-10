# NVAPI (NVIDIA, MIT): optional. When present, the engine writes the running executable's NVIDIA
# driver profile (maximum performance, the discrete GPU; Source/Engine/Runtime/GpuDriverProfile.cpp).
# nvapi64.lib is linked statically; at run time it talks to the driver's own nvapi64.dll, so on
# machines without an NVIDIA driver it does nothing. Pinned to one commit of NVIDIA's repository:
# taken from SWIM_NVAPI_DIR when that folder has the SDK, else fetched through CPM (skipped
# offline). Sets SWIM_NVAPI_AVAILABLE.

set(SWIM_NVAPI_COMMIT "51e5aae4bc40c3ccd3fb7d4dfd94256e7bfc496e" CACHE INTERNAL "Pinned NVAPI commit")
set(SWIM_NVAPI_DIR "${PROJECT_SOURCE_DIR}/.cache/nvapi/51e5aae" CACHE PATH "Folder with the NVAPI SDK (nvapi.h, amd64/nvapi64.lib)")
option(SWIM_ENABLE_NVAPI "Use NVAPI for the NVIDIA driver profile when the SDK is available" ON)

set(SWIM_NVAPI_AVAILABLE OFF)

if(WIN32 AND SWIM_ENABLE_NVAPI AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$"
	AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(swim_nvapi_root "${SWIM_NVAPI_DIR}")

	if(NOT EXISTS "${swim_nvapi_root}/nvapi.h" AND NOT FETCHCONTENT_FULLY_DISCONNECTED AND COMMAND CPMAddPackage)
		CPMAddPackage(NAME nvapi GITHUB_REPOSITORY NVIDIA/nvapi GIT_TAG ${SWIM_NVAPI_COMMIT} DOWNLOAD_ONLY YES)
		if(nvapi_ADDED)
			set(swim_nvapi_root "${nvapi_SOURCE_DIR}")
		endif()
	endif()

	if(EXISTS "${swim_nvapi_root}/nvapi.h" AND EXISTS "${swim_nvapi_root}/amd64/nvapi64.lib")
		add_library(SwimNvapi STATIC IMPORTED GLOBAL)
		set_target_properties(SwimNvapi PROPERTIES
			IMPORTED_LOCATION "${swim_nvapi_root}/amd64/nvapi64.lib"
			INTERFACE_INCLUDE_DIRECTORIES "${swim_nvapi_root}")
		set(SWIM_NVAPI_AVAILABLE ON)
		message(STATUS "NVAPI: ${swim_nvapi_root}")
	else()
		message(STATUS "NVAPI: not available (no NVIDIA driver profile)")
	endif()
endif()
